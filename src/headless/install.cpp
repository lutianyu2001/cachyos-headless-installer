// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/install.hpp"
#include "headless/files.hpp"
#include "headless/format.hpp"
#include "headless/messages.hpp"
#include "headless/packages.hpp"
#include "headless/post_install.hpp"
#include "headless/run.hpp"

#include "install_observers.hpp"

// import cachyos
#include "cachyos/installer_config.hpp"
#include "cachyos/logging.hpp"
#include "cachyos/run_from_config.hpp"
#include "cachyos/session.hpp"

// import gucc
#include "gucc/io_utils.hpp"
#include "gucc/process.hpp"

#include <sys/mount.h>  // for mount, MS_BIND
#include <sys/stat.h>   // for chmod
#include <unistd.h>     // for chdir

#include <algorithm>   // for transform
#include <array>       // for array
#include <cctype>      // for tolower
#include <filesystem>  // for create_directories, exists, rename
#include <fstream>     // for ifstream

#include <fmt/format.h>
#include <spdlog/spdlog.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// what the installer and this program call in the environment
constexpr std::array kPrograms{"arch-install-scripts"sv, "btrfs-progs"sv, "e2fsprogs"sv, "xfsprogs"sv, "f2fs-tools"sv,
    "zfs-utils"sv, "cryptsetup"sv, "dosfstools"sv, "efibootmgr"sv, "refind"sv, "xkeyboard-config"sv, "openssh"sv};

auto fail(std::string_view text) noexcept -> int {
    error(text);
    return 1;
}

// The SSH host keys, a file each, named by its kind as sshd wants them, with its public half.
auto write_ssh_keys(const std::string& keys, const std::string& directory) noexcept -> std::expected<void, std::string> {
    std::error_code failed{};
    fs::create_directories(directory, failed);
    fs::permissions(directory, fs::perms::owner_all, failed);
    std::string key{};
    int number{0};
    const auto finish = [&]() -> std::expected<void, std::string> {
        const auto file = fmt::format("{}/key{}", directory, ++number);
        if (!write_file(file, key, 0600)) {
            return std::unexpected(fmt::format("could not write \"{}\"", file));
        }
        key.clear();
        // 256 SHA256:... comment (ED25519)
        const auto described = run({"ssh-keygen", "-l", "-f", file}, {.quiet = true}).output;
        const auto open      = described.rfind('(');
        if (open == std::string::npos || !described.ends_with(')')) {
            return std::unexpected("`ssh_host_keys`: one of them is not a private key without a passphrase"s);
        }
        std::string kind{described.substr(open + 1, described.size() - open - 2)};
        std::ranges::transform(kind, kind.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
        const auto named = fmt::format("{}/ssh_host_{}_key", directory, kind);
        fs::rename(file, named, failed);
        const auto public_half = run({"ssh-keygen", "-y", "-f", named}, {.quiet = true});
        if (failed || !public_half.ok() || !write_file(named + ".pub", public_half.output + "\n")) {
            return std::unexpected("`ssh_host_keys`: could not work out the public half of one of them"s);
        }
        return {};
    };
    for (const auto line : lines_of(keys)) {
        if (line.contains("-----BEGIN "sv) && !key.empty()) {
            if (auto written = finish(); !written) {
                return written;
            }
        }
        if (!key.empty() || line.contains("-----BEGIN "sv)) {
            key += line;
            key += '\n';
        }
    }
    return key.empty() ? std::expected<void, std::string>{} : finish();
}

// whether the keyboard layout has the variant, by the list X11's keyboard data comes with
auto has_variant(std::string_view layout, std::string_view variant) noexcept -> bool {
    std::string section{};
    for (const auto line : lines_of(read_file("/usr/share/X11/xkb/rules/base.lst"))) {
        const auto words = words_of(line);
        if (words.size() >= 2 && words[0] == "!"sv) {
            section = words[1];
        } else if (section == "variant"sv && words.size() >= 2 && words[0] == variant && words[1] == fmt::format("{}:", layout)) {
            return true;
        }
    }
    return false;
}

// pacstrap and arch-chroot would mount the firmware's variables into the new system, where the boot loaders'
// install commands write boot entries. They are given the new system without them, among the mounts of this
// install alone. refind-install, which runs outside the new system, is kept from trying to write one, which it
// would report as a problem of the install.
auto without_firmware_variables(const std::string& shared, bool refind) noexcept -> std::expected<void, std::string> {
    constexpr auto test = "[[ -d '$1/sys/firmware/efi/efivars' ]]"sv;
    // The changed copies go into a file system of their own: programs may not be run from where `shared` is
    // (/run is mounted `noexec`). It is gone with the mounts of this install.
    const auto copies = shared + "/tools";
    std::error_code failed{};
    fs::create_directories(copies, failed);
    if (::mount("tmpfs", copies.c_str(), "tmpfs", 0, "mode=755") != 0) {
        return std::unexpected("could not make a place for the changed pacstrap and arch-chroot"s);
    }
    for (const auto tool : {"pacstrap"sv, "arch-chroot"sv}) {
        const auto original = fmt::format("/usr/bin/{}", tool);
        auto script         = read_file(original);
        const auto at       = script.find(test);
        if (at == std::string::npos) {
            return std::unexpected(fmt::format("\"{}\" is not as expected: cannot keep it from the firmware's variables", tool));
        }
        script.replace(at, test.size(), "false");
        if (script.contains(test) || !script.contains("chroot_maybe_add_mount \"false\""sv)) {
            return std::unexpected(fmt::format("\"{}\" is not as expected: cannot keep it from the firmware's variables", tool));
        }
        const auto changed = fmt::format("{}/{}", copies, tool);
        if (!write_file(changed, script, 0755) || ::chmod(changed.c_str(), 0755) != 0
            || ::mount(changed.c_str(), original.c_str(), nullptr, MS_BIND, nullptr) != 0) {
            return std::unexpected(fmt::format("could not put the changed \"{}\" in place", tool));
        }
    }
    if (refind) {
        constexpr auto call = "\n      AddBootEntry\n"sv;
        const auto original = "/usr/bin/refind-install"s;
        auto script         = read_file(original);
        const auto at       = script.find(call);
        if (at == std::string::npos || script.find(call, at + 1) != std::string::npos) {
            return std::unexpected("refind-install is not as expected: cannot keep it from writing a boot entry"s);
        }
        script.replace(at, call.size(), "\n");
        const auto changed = copies + "/refind-install";
        if (!write_file(changed, script, 0755) || ::chmod(changed.c_str(), 0755) != 0
            || ::mount(changed.c_str(), original.c_str(), nullptr, MS_BIND, nullptr) != 0) {
            return std::unexpected("could not put the changed refind-install in place"s);
        }
    }
    return {};
}

auto random_hex() noexcept -> std::string {
    std::array<unsigned char, 16> bytes{};
    std::ifstream{"/dev/urandom", std::ios::binary}.read(reinterpret_cast<char*>(bytes.data()), bytes.size());  // NOLINT
    std::string text{};
    for (const auto byte : bytes) {
        text += fmt::format("{:02x}", byte);
    }
    return text;
}

}  // namespace

auto make_ready(const Prepared& prepared, const std::string& shared, bool live_medium) noexcept -> int {
    const auto& settings = prepared.settings;
    std::vector<std::string> pacman{"pacman", "--noconfirm", "--needed"};
    std::error_code failed{};
    if (!live_medium) {
        // the image has no machine id, which systemd-tmpfiles takes for a system not yet set up
        if (!write_file("/etc/machine-id", random_hex() + "\n")) {
            return fail("could not write \"/etc/machine-id\" in the environment of the install");
        }
        // a root file system of this program's own is brought up to date as a whole
        pacman.emplace_back("-Syu");
    } else {
        pacman.emplace_back("-Sy");
        // A live system started from an ISO has no kernel in /boot, so the hook that builds its initial
        // ramdisks again after these packages fails, with errors that read as the install's own. It never starts
        // from them: this run of pacman leaves that hook out. `--hookdir` takes the place of the configured
        // directories, so they are given again.
        const auto hooks = shared + "/hooks";
        fs::create_directories(hooks, failed);
        fs::create_symlink("/dev/null", hooks + "/90-mkinitcpio-install.hook", failed);
        for (auto& directory : words_of(run({"pacman-conf", "HookDir"}, {.quiet = true}).output)) {
            if (fs::is_directory(directory, failed)) {
                pacman.insert(pacman.end(), {"--hookdir", std::move(directory)});
            }
        }
        pacman.insert(pacman.end(), {"--hookdir", hooks});
    }
    pacman.insert(pacman.end(), kPrograms.begin(), kPrograms.end());
    msg2("installing the programs the install calls");
    if (!run(pacman, {.show = true}).ok()) {
        return fail("pacman could not install the programs the install calls");
    }

    msg2("working out the packages");
    if (auto written = write_package_lists(settings, shared + "/net-profiles.toml"); !written) {
        return fail(written.error());
    }
    if (!settings.keymap_variant.empty() && !has_variant(settings.keymap, settings.keymap_variant)) {
        return fail(fmt::format("`keymap_variant`: the keyboard layout \"{}\" has no variant \"{}\"", settings.keymap, settings.keymap_variant));
    }
    const auto& firewall = settings.firewall;
    if (!firewall.allow.empty() || !firewall.deny.empty()) {
        const auto taken = firewall_names(settings, shared + "/firewall");
        if (!taken) {
            return fail(taken.error());
        }
        if (const auto problem = check_firewall_names(firewall, *taken, names_in_database("/etc/protocols")); !problem.empty()) {
            return fail(problem);
        }
    }
    if (!prepared.target.ssh_keys.empty()) {
        if (auto written = write_ssh_keys(prepared.target.ssh_keys, shared + "/ssh"); !written) {
            return fail(written.error());
        }
    }
    return 0;
}

auto install_once(const Prepared& prepared, const std::string& shared) noexcept -> int {
    const auto& settings = prepared.settings;
    const auto& target   = prepared.target;

    // lets go of the root partition however this ends
    struct Release {
        const Settings& settings;
        ~Release() { release(settings); }
    } const at_end{settings};

    if (auto kept = without_firmware_variables(shared, prepared.settings.boot_loader == "refind"sv); !kept) {
        return fail(kept.error());
    }
    // the installer mounts the new system there; something else may be mounted there now
    if (::chdir("/") != 0) {
        return fail("could not change to \"/\"");
    }
    if (run({"mountpoint", "-q", "/mnt"}).ok()) {
        static_cast<void>(run({"umount", "-R", "-l", "/mnt"}, {.show = true}));
    }
    if (auto formatted = format(prepared); !formatted) {
        return fail(formatted.error());
    }

    using cachyos::installer::PartitionConfig;
    using cachyos::installer::PartitionType;
    const bool grub = settings.boot_loader == "grub"sv;
    // the real password is set once the system is installed, where it can be taken hashed
    const auto throwaway = random_hex();
    std::string kernels{};
    for (const auto& kernel : settings.kernels) {
        kernels += kernels.empty() ? "" : " ";
        kernels += kernel;
    }
    bool set_up{false};

    cachyos::installer::InstallerConfig config{};
    config.menus         = 1;
    config.headless_mode = true;
    config.device        = target.disk_dev;
    config.fs_name       = settings.root_file_system;
    config.partitions    = {
        // GRUB reads the kernels from the root partition; the other boot loaders want them in the EFI system
        // partition
        PartitionConfig{.name = target.esp_dev, .mountpoint = grub ? "/boot/efi" : "/boot", .size = "1G", .fs_name = "vfat", .type = PartitionType::Boot},
        PartitionConfig{.name = target.root_dev, .mountpoint = "/", .size = "100%", .fs_name = settings.root_file_system, .type = PartitionType::Root},
    };
    config.use_default_subvolumes = true;
    config.hostname               = settings.host_name;
    config.locale                 = settings.locale;
    config.xkbmap                 = settings.keymap;
    config.timezone               = settings.timezone;
    config.user_name              = settings.user_name;
    config.user_pass              = throwaway;
    config.root_pass              = throwaway;
    config.user_shell             = settings.user_shell;
    config.kernel                 = kernels;
    // The installer has a list of its own for most desktops; the others get all their packages from the
    // graphical installer's group.
    const auto& desktops = settings.desktops;
    std::string names{};
    if (desktops.size() > 1 || (desktops.front() != "none"sv && desktops.front() != "mangowm"sv)) {
        for (const auto& desktop : desktops) {
            names += names.empty() ? "" : " ";
            names += desktop;
        }
    }
    config.desktop           = names;
    config.bootloader        = settings.boot_loader;
    config.autologin         = settings.autologin;
    config.carry_network     = false;
    // for Limine the installer would look for other systems itself, with a program that is not here; GRUB's own
    // default is left to it
    config.os_prober         = settings.boot_loader != "limine"sv;
    config.hw_clock          = "utc";
    config.net_profiles_path = fmt::format("file://{}/net-profiles.toml", shared);
    if (!prepared.passphrase.empty() && settings.encrypt_root) {
        (settings.root_file_system == "zfs"sv ? config.zfs_passphrase : config.luks_passphrase) = prepared.passphrase;
    }
    config.post_install_hook = [&](const std::string& mountpoint) -> std::expected<void, std::string> {
        auto done = post_install(prepared, shared, mountpoint);
        set_up    = done.has_value();
        return done;
    };

    // shared logger needs to be installed in own registry
    spdlog::set_default_logger(cachyos::installer::logging::init());
    gucc::utils::default_runner().set_dry_run(false);
    cachyos::installer::logging::attach_stdout_sink();
    cachyos::installer::InstallSession session{gucc::utils::default_runner()};
    tui::detail::ScriptStdoutObserver script_output{};
    const auto output_handle = session.add_observer(script_output);

    const auto result = cachyos::installer::run_from_config(config, session);
    // to the installer, packages it could not install are only a warning
    bool packages_missing{false};
    for (const auto& warn : result.warnings) {
        spdlog::warn("install warning: {}", warn);
        packages_missing = packages_missing || warn.starts_with("failed to install packages"sv);
    }
    for (const auto& err : result.errors) {
        spdlog::error("install error: {}", err);
    }
    spdlog::shutdown();
    if (!result.success) {
        return fail("the installer failed");
    }
    if (packages_missing) {
        return fail("the installer could not install every package");
    }
    // a failure after the system is installed is only a warning to the installer
    if (!set_up) {
        return fail("the system is installed, but setting it up did not finish");
    }
    return 0;
}

}  // namespace headless
