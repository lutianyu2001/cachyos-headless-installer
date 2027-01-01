// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: replaced the interactive program by the unattended install.

#include "definitions.hpp"

#include "headless/ask.hpp"
#include "headless/boot_entry.hpp"
#include "headless/download_directory.hpp"
#include "headless/environment.hpp"
#include "headless/format.hpp"
#include "headless/install.hpp"
#include "headless/licenses.hpp"
#include "headless/messages.hpp"
#include "headless/others.hpp"
#include "headless/prepare.hpp"
#include "headless/run.hpp"
#include "headless/scripts.hpp"
#include "headless/signals.hpp"

#include <fcntl.h>     // for open, O_WRONLY, O_CREAT, O_TRUNC, O_CLOEXEC
#include <sys/stat.h>  // for umask
#include <unistd.h>    // for geteuid, execvp, close

#include <csignal>      // for SIGINT
#include <filesystem>   // for exists, is_directory
#include <memory>       // for unique_ptr
#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for move
#include <vector>       // for vector

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace {

constexpr std::string_view kUsage = R"(Installs CachyOS onto one partition of this computer, without anyone attending it: the settings come from a
file, and whatever the file leaves out is asked at the start. Only that partition is formatted, and only CachyOS's
boot loader and recovery image are written to the EFI system partition; other systems on the disk stay as they are.
Everything is downloaded before anything is changed, and the install itself needs no connection to the internet.

Usage:
  cachyos-headless-installer <SETTINGS>                   asks what is missing, shows the plan, and asks whether to
                                                          install or only to download
  cachyos-headless-installer --yes <SETTINGS>             downloads and installs without asking
  cachyos-headless-installer --download-only <SETTINGS>   downloads what the install needs, installs nothing
  cachyos-headless-installer --check <SETTINGS>           checks the settings and the partitions, changes nothing

  --download-dir <DIR>  where the downloaded files go and are looked for: "cachyos_downloads" beside the program
                        unless given
  --any-computer        with `--download-only`: download for computers with other hardware than this one
  --version             print the version
  --licenses            print the licences of the program and of the libraries built into it
  --help                print this

<SETTINGS> is a TOML file, which may take its values from other files with `extends`. Runs as root, on a computer
started in UEFI mode. Without a connection to the internet it installs from the files downloaded before.
)";

constexpr auto kLog = "/var/log/cachyos-headless-installer.log"sv;

// what an install that was cut short leaves open in the kernel, and a kernel module loaded for the install
class Kernel final {
 public:
    explicit Kernel(const headless::Settings& settings) noexcept : m_settings(settings) { }
    ~Kernel() {
        std::error_code failed{};
        const bool pool   = m_settings.root_file_system == "zfs"sv && fs::is_directory(fmt::format("/proc/spl/kstat/zfs/{}", headless::kPool), failed);
        const bool mapped = m_settings.root_file_system != "zfs"sv && fs::exists(fmt::format("/dev/mapper/{}", headless::kMapper), failed);
        if (m_environment != nullptr && (pool || mapped)) {
            static_cast<void>(m_environment->run([&] {
                headless::release(m_settings);
                return 0;
            }));
        }
        // it goes again, unless something else has come to use it
        if (!m_loaded.empty()) {
            static_cast<void>(headless::run({"modprobe", "-r", m_loaded}, {.quiet = true}));
        }
    }
    Kernel(const Kernel&)                    = delete;
    Kernel(Kernel&&)                         = delete;
    auto operator=(const Kernel&) -> Kernel& = delete;
    auto operator=(Kernel&&) -> Kernel&      = delete;

    [[nodiscard]] auto load(const std::string& module) noexcept -> bool {
        std::error_code failed{};
        const bool there = fs::is_directory(fmt::format("/sys/module/{}", module), failed);
        if (!headless::run({"modprobe", module}).ok()) {
            return false;
        }
        if (!there) {
            m_loaded = module;
        }
        return true;
    }
    void installing(headless::Environment& environment) noexcept { m_environment = &environment; }

 private:
    const headless::Settings& m_settings;
    std::string m_loaded{};
    // where the install runs, once it does
    headless::Environment* m_environment{nullptr};
};

// what a status says that no message was printed for: the program itself was at fault
auto crash(int status) noexcept -> std::string {
    return status > 128 ? fmt::format(" (it was ended by signal {})", status - 128) : ""s;
}

enum class Wish : unsigned char { GoOn, Leave, Stop };

// what the user wants who interrupted the download
auto ask_wish() noexcept -> Wish {
    using namespace headless;
    if (interrupted() != SIGINT || !can_ask()) {
        return Wish::Leave;
    }
    forget_signal();
    fmt::print("\n");
    msg("The download is paused; nothing was changed");
    msg2("\"Enter\": go on");
    msg2("\"leave\": end here and keep what was downloaded, for another run");
    msg2("\"stop\", or \"Ctrl+C\" again: end here and delete what this run downloaded");
    while (true) {
        const auto answer = ask_line("Go on, leave or stop");
        if (!answer) {
            return interrupted() != 0 ? Wish::Stop : Wish::Leave;
        }
        if (*answer == "stop"sv) {
            return Wish::Stop;
        }
        if (answer->empty()) {
            return Wish::GoOn;
        }
        if (*answer == "leave"sv) {
            return Wish::Leave;
        }
    }
}

auto install(const headless::Prepared& prepared, headless::DownloadDirectory& downloads) noexcept -> int {
    using namespace headless;
    const auto& settings = prepared.settings;
    const auto& target   = prepared.target;

    const int log = ::open(std::string{kLog}.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (log < 0) {
        error(fmt::format("could not write the log \"{}\"", kLog));
        return 1;
    }
    const auto stopped = [&](std::string_view why) {
        error(why);
        ::close(log);
        return interrupted() != 0 ? 128 + interrupted() : 1;
    };

    // before the download: without them there is nothing to download for
    std::unique_ptr<Environment> environment{};
    Kernel kernel{settings};
    if (!prepared.download_only) {
        if (settings.root_file_system == "zfs"sv && !kernel.load("zfs")) {
            return stopped("the ZFS kernel module does not load");
        }
        if (settings.root_file_system != "zfs"sv && settings.encrypt_root && !kernel.load("dm_crypt")) {
            return stopped("the kernel module for encrypted devices (dm_crypt) does not load");
        }
    }

    // ------------------------------------------------------------ everything that needs the internet
    constexpr auto pacman_lock = "/var/lib/pacman/db.lck"sv;
    std::error_code failed{};
    const bool locked_before = fs::exists(pacman_lock, failed);
    for (bool go_on{false};; go_on = true) {
        msg("Downloading everything the install needs");
        msg2(fmt::format("into: {}", downloads.path()));
        const bool connected = online();
        std::string problem{};
        if (interrupted() == 0) {
            if (!connected) {
                if (downloads.finished_on().empty()) {
                    return stopped("there is no connection to the internet, and the download directory does not hold what an install needs");
                }
                msg2(fmt::format("no connection to the internet: using what was downloaded on {}", downloads.finished_on()));
            }
            auto made = Environment::make(log, downloads.path(), connected, prepared.any_computer);
            if (made) {
                environment = std::move(*made);
                const Readying how{.direct = environment->direct(), .online = connected, .go_on = go_on};
                if (const int status = environment->run([&] { return make_ready(prepared, environment->shared(), how); }); status != 0) {
                    problem = fmt::format("could not prepare the install{}; nothing was changed", crash(status));
                } else if (auto ran = run_download_scripts(settings, downloads.path(), connected); !ran) {
                    problem = fmt::format("{}; nothing was changed", ran.error());
                } else if (connected) {
                    keep_newest_image(downloads.path());
                }
            } else {
                problem = made.error();
            }
        }
        if (interrupted() == 0) {
            if (!problem.empty()) {
                return stopped(problem);
            }
            break;
        }
        // it is made anew from what is downloaded by now: pacman may have been stopped in the middle of its work
        if (environment && environment->direct() && !locked_before) {
            fs::remove(pacman_lock, failed);
        }
        environment.reset();
        const int signal = interrupted();
        switch (ask_wish()) {
        case Wish::GoOn:
            continue;
        case Wish::Leave:
            msg(fmt::format("Stopped: nothing was changed. What was downloaded is in \"{}\", and another run goes on from there", downloads.path()));
            ::close(log);
            return 128 + signal;
        case Wish::Stop:
            downloads.discard();
            msg("Stopped: nothing was changed, and what was downloaded is deleted");
            ::close(log);
            return 128 + signal;
        }
    }
    const auto size = fmt::format("{} MiB", (downloads.size() + (1ULL << 20) - 1) >> 20);
    if (prepared.download_only) {
        ::close(log);
        msg(fmt::format("Done. Everything the install needs is in \"{}\" ({})", downloads.path(), size));
        if (prepared.any_computer) {
            msg2("copy it, this program and the settings to the other computer: beside the program it is found by itself, "
                 "elsewhere `--download-dir <DIR>` names it");
        }
        msg2("the install needs no connection to the internet: run this program with the same settings");
        return 0;
    }

    // ------------------------------------------------------------ the install
    const auto before = look_at_others(target);
    if (!before.seen) {
        return stopped("could not read the partition table, the boot entries and the EFI system partition; nothing was changed");
    }
    msg("Installing CachyOS");
    kernel.installing(*environment);
    const int status = environment->run([&] { return install_once(prepared, environment->shared()); }, false);

    msg("Checking that nothing else changed");
    const auto after = look_at_others(target);
    if (!after.seen) {
        warning("could not read the partition table, the boot entries and the EFI system partition again");
    } else if (others_changed(before, after)) {
        warning("the partition table, the boot entries or other files of the EFI partition changed, as listed above");
    } else {
        msg2("the partition table, the boot entries and the other systems' boot files are as they were");
    }
    if (status != 0) {
        return stopped(fmt::format("the install did not finish{}, see \"{}\". It can be run again.", crash(status), kLog));
    }

    const auto entry = set_boot_entry(prepared);
    if (!entry) {
        return stopped(entry.error());
    }
    ::close(log);
    msg(fmt::format("Done. CachyOS is installed on \"{}\"", target.root_dev));
    if (entry->empty()) {
        msg2("the firmware has no boot entry for it: start it from another system's boot menu");
    } else if (first_boot_entry() != *entry) {
        msg2(fmt::format("to start it once: `efibootmgr --bootnext {}`, then restart; or choose CachyOS in the firmware's boot menu", *entry));
    } else {
        msg2("restart to start it");
    }
    msg2(fmt::format("the downloaded files are no longer needed and can be deleted: \"{}\" ({})", downloads.path(), size));
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    using namespace headless;
    std::string settings_file{};
    std::string directory{};
    PrepareOptions options{};
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument{argv[i]};
        if (argument == "--help"sv || argument == "-h"sv) {
            fmt::print("{}", kUsage);
            return 0;
        }
        if (argument == "--version"sv) {
            fmt::print("cachyos-headless-installer {}\n", INSTALLER_VERSION);
            return 0;
        }
        if (argument == "--licenses"sv) {
            return print_licenses() ? 0 : 1;
        }
        if (argument == "--check"sv) {
            options.check_only = true;
        } else if (argument == "--yes"sv) {
            options.yes = true;
        } else if (argument == "--download-only"sv) {
            options.download_only = true;
        } else if (argument == "--any-computer"sv) {
            options.any_computer = true;
        } else if (argument == "--download-dir"sv && i + 1 < argc) {
            directory = argv[++i];
        } else if (argument.starts_with('-') || !settings_file.empty()) {
            error(fmt::format("unknown option \"{}\" (see `--help`)", argument));
            return 1;
        } else {
            settings_file = argument;
        }
    }
    if (settings_file.empty()) {
        error("no settings file given (see `--help`)");
        return 1;
    }
    if (options.any_computer && !options.download_only) {
        error("`--any-computer` goes with `--download-only`");
        return 1;
    }
    // everything it does needs root
    if (::geteuid() != 0) {
        if (!installed("sudo"sv)) {
            error("this has to run as root");
            return 1;
        }
        // by its own path: sudo looks a bare name up elsewhere than the shell did
        std::error_code failed{};
        auto self = fs::read_symlink("/proc/self/exe", failed).string();
        std::vector<char*> again{const_cast<char*>("sudo"), const_cast<char*>("--"), failed ? argv[0] : self.data()};  // NOLINT(cppcoreguidelines-pro-type-const-cast)
        again.insert(again.end(), argv + 1, argv + argc);
        again.push_back(nullptr);
        ::execvp("sudo", again.data());
        error("could not start sudo");
        return 1;
    }

    // The new system's directories get their modes from it: with a stricter one, such as 077, its users could read
    // neither /usr nor /etc. What is secret is given its own mode where it is written.
    ::umask(022);

    watch_signals();
    const auto prepared = prepare(settings_file, options);
    if (!prepared) {
        // without a message: the user declined, which was said already
        if (!prepared.error().empty()) {
            error(prepared.error());
        }
        return interrupted() != 0 ? 128 + interrupted() : 1;
    }
    if (options.check_only) {
        return 0;
    }
    auto downloads = DownloadDirectory::open(directory.empty() ? default_download_directory() : directory);
    if (!downloads) {
        error(downloads.error());
        return 1;
    }
    const int status = install(*prepared, *downloads);
    downloads->hand_over();
    return interrupted() != 0 ? 128 + interrupted() : status;
}
