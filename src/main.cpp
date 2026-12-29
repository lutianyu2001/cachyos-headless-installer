// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: replaced the interactive program by the unattended install.

#include "definitions.hpp"

#include "headless/boot_entry.hpp"
#include "headless/environment.hpp"
#include "headless/format.hpp"
#include "headless/install.hpp"
#include "headless/licenses.hpp"
#include "headless/messages.hpp"
#include "headless/others.hpp"
#include "headless/prepare.hpp"
#include "headless/run.hpp"
#include "headless/signals.hpp"

#include <fcntl.h>   // for open, O_WRONLY, O_CREAT, O_TRUNC, O_CLOEXEC
#include <unistd.h>  // for geteuid, execvp, close

#include <chrono>       // for seconds
#include <filesystem>   // for exists, is_directory
#include <string>       // for string
#include <string_view>  // for string_view
#include <thread>       // for sleep_for
#include <vector>       // for vector

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace {

constexpr std::string_view kUsage = R"(Installs CachyOS onto one partition of this computer, without anyone attending it: the settings come from a
file, and whatever the file leaves out is asked at the start. Only that partition is formatted, and only CachyOS's
boot loader is written to the EFI system partition; other systems on the disk stay as they are.

Usage:
  cachyos-headless-installer <SETTINGS>           asks what is missing, shows the plan, and installs once both
                                                  questions are answered with \"yes\"
  cachyos-headless-installer --yes <SETTINGS>     installs without the two questions
  cachyos-headless-installer --check <SETTINGS>   checks the settings and the partitions, changes nothing

  --cache-dir <DIR>   keep what is downloaded (CachyOS's root file system, the packages) in <DIR> for another run
  --version           print the version
  --licenses          print the licences of the program and of the libraries built into it
  --help              print this

<SETTINGS> is a TOML file, which may take its values from other files with `extends`. Runs as root, on a computer
started in UEFI mode, with a connection to the internet.
)";

constexpr auto kLog = "/var/log/cachyos-headless-installer.log"sv;
// what pacman says when a mirror fails in the middle of the downloads, or serves a database it is updating
constexpr auto kDownloadFailures = {"failed retrieving file"sv, "download library error"sv, "failed to synchronize all databases"sv};

// what an install that was cut short leaves open in the kernel, and a kernel module loaded for the install
class Kernel final {
 public:
    Kernel(headless::Environment& environment, const headless::Settings& settings) noexcept
      : m_environment(environment), m_settings(settings) { }
    ~Kernel() {
        std::error_code failed{};
        const bool pool   = m_settings.root_file_system == "zfs"sv && fs::is_directory(fmt::format("/proc/spl/kstat/zfs/{}", headless::kPool), failed);
        const bool mapped = m_settings.root_file_system != "zfs"sv && fs::exists(fmt::format("/dev/mapper/{}", headless::kMapper), failed);
        if (m_installing && (pool || mapped)) {
            static_cast<void>(m_environment.run([&] {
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
    void installing() noexcept { m_installing = true; }

 private:
    headless::Environment& m_environment;
    const headless::Settings& m_settings;
    std::string m_loaded{};
    bool m_installing{false};
};

auto install(const headless::Prepared& prepared, const std::string& cache) noexcept -> int {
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

    msg("Preparing the environment of the install");
    auto environment = Environment::make(log, cache);
    if (!environment) {
        return stopped(environment.error());
    }
    Kernel kernel{**environment, settings};
    if (settings.root_file_system == "zfs"sv && !kernel.load("zfs")) {
        return stopped("the ZFS kernel module does not load");
    }
    if (settings.root_file_system != "zfs"sv && settings.encrypt_root && !kernel.load("dm_crypt")) {
        return stopped("the kernel module for encrypted devices (dm_crypt) does not load");
    }
    const auto& shared = (*environment)->shared();
    if ((*environment)->run([&] { return make_ready(prepared, shared, (*environment)->direct()); }) != 0) {
        return stopped("could not prepare the install; nothing was changed");
    }

    const auto before = look_at_others(target);
    if (!before.seen) {
        return stopped("could not read the partition table, the boot entries and the EFI system partition; nothing was changed");
    }

    // A mirror that fails in the middle of the downloads ends the installer. What was downloaded is kept, so the
    // install is started again, three times at most; any other failure ends it at once.
    msg("Installing CachyOS");
    kernel.installing();
    int status{};
    for (int attempt = 1;; ++attempt) {
        bool download_failed{false};
        status = (*environment)->run([&] { return install_once(prepared, shared); }, [&](std::string_view line) {
            for (const auto failure : kDownloadFailures) {
                download_failed = download_failed || line.contains(failure);
            }
        });
        if (status == 0 || !download_failed || attempt == 3 || interrupted() != 0) {
            if (status != 0 && download_failed) {
                error(fmt::format("the installer could not download the packages, tried {} times", attempt));
            }
            break;
        }
        msg(fmt::format("Downloading the packages failed: starting the install again (attempt {} of 3)", attempt + 1));
        std::this_thread::sleep_for(std::chrono::seconds{20});
    }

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
        return stopped(fmt::format("the install did not finish, see \"{}\". It can be run again.", kLog));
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
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    using namespace headless;
    std::string settings_file{};
    std::string cache{};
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
        } else if (argument == "--cache-dir"sv && i + 1 < argc) {
            cache = argv[++i];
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
    const int status = install(*prepared, cache);
    return interrupted() != 0 ? 128 + interrupted() : status;
}
