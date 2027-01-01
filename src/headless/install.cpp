// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/install.hpp"
#include "headless/file_system.hpp"
#include "headless/files.hpp"
#include "headless/format.hpp"
#include "headless/keyboard.hpp"
#include "headless/messages.hpp"
#include "headless/packages.hpp"
#include "headless/post_install.hpp"
#include "headless/run.hpp"
#include "headless/scripts.hpp"
#include "headless/stock.hpp"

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

#include <algorithm>   // for contains, transform
#include <array>       // for array
#include <cctype>      // for tolower
#include <filesystem>  // for create_directories, exists, rename
#include <fstream>     // for ifstream
#include <memory>      // for make_shared
#include <ranges>      // for views::split

#include <fmt/format.h>
#include <spdlog/spdlog.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// what the installer and this program call in the environment
constexpr std::array kPrograms{"arch-install-scripts"sv, "btrfs-progs"sv, "e2fsprogs"sv, "xfsprogs"sv, "f2fs-tools"sv,
    "zfs-utils"sv, "cryptsetup"sv, "dosfstools"sv, "efibootmgr"sv, "refind"sv, "xkeyboard-config"sv, "openssh"sv, "chwd"sv};
// what pacman tells CachyOS's and Arch Linux's packages by
constexpr std::array kKeyrings{"archlinux-keyring"sv, "cachyos-keyring"sv};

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

// What the install itself mounts a file system with: its settings without those that would keep the system from being
// written to it. The new system has them all from its first start on.
auto options_for_install(const std::string& options) noexcept -> std::string {
    constexpr std::array later{"ro"sv, "noexec"sv, "nosuid"sv, "nodev"sv, "user"sv, "users"sv, "owner"sv, "group"sv, "noauto"sv, "nofail"sv};
    std::string kept{"defaults"};
    for (const auto part : options | std::views::split(',')) {
        const std::string_view option{part};
        if (!std::ranges::contains(later, option) && !option.starts_with("x-"sv)) {
            kept += fmt::format(",{}", option);
        }
    }
    return kept;
}

// whether the file systems take the options they are to be mounted with
auto check_options(const Settings& settings, const std::string& shared) noexcept -> std::expected<void, std::string> {
    if (!settings.root_mount_options.empty()) {
        if (const auto tried = try_options(settings.root_file_system, settings.root_mount_options, shared); !tried) {
            return std::unexpected(fmt::format("`root_mount_options`: {}", tried.error()));
        }
    }
    for (const auto& entry : settings.partitions_to_format) {
        if (!entry.mount_options.empty()) {
            if (const auto tried = try_options(entry.file_system, entry.mount_options, shared); !tried) {
                return std::unexpected(fmt::format("`partitions_to_format`, \"{}\": `mount_options`: {}", entry.partition, tried.error()));
            }
        }
    }
    return {};
}

// pacstrap and arch-chroot would mount the firmware's variables into the new system, where the boot loaders'
// install commands write boot entries. They are given the new system without them, among the mounts of this
// install alone. refind-install, which runs outside the new system, is kept from trying to write one, which it
// would report as a problem of the install. arch-chroot also shows the new system the downloaded packages and the
// repositories on this disk: it has /run, and not what is mounted below it, as `shared` can be.
auto change_tools(const std::string& shared, bool refind) noexcept -> std::expected<void, std::string> {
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
        if (tool == "arch-chroot"sv) {
            constexpr auto set_up = "$setup \"$chrootdir\" || die "sv;
            const auto line       = script.find(set_up);
            const auto end        = script.find('\n', line);
            if (line == std::string::npos || end == std::string::npos || script.find(set_up, line + 1) != std::string::npos) {
                return std::unexpected("\"arch-chroot\" is not as expected: cannot show the new system the downloaded packages"s);
            }
            script.insert(end + 1, fmt::format("  mkdir -p \"$chrootdir{0}{1}\" \"$chrootdir{0}{2}\" &&\n"
                                               "    chroot_add_mount {0}{1} \"$chrootdir{0}{1}\" --bind &&\n"
                                               "    chroot_add_mount {0}{2} \"$chrootdir{0}{2}\" --bind &&\n"
                                               "    chroot_add_mount {0}{3} \"$chrootdir/var/cache/pacman/pkg\" --bind || die 'failed to mount the packages'\n",
                                       shared, kDownloads, kRepositories, kPackages));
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

auto make_ready(const Prepared& prepared, const std::string& shared, const Readying& how) noexcept -> int {
    const auto& settings = prepared.settings;
    std::error_code failed{};
    // the installer's library writes to it whether there is one or not; what it says here is of no use to the user
    spdlog::set_default_logger(std::make_shared<spdlog::logger>("ready"));
    gucc::utils::default_runner().set_dry_run(false);
    // the image has no machine id, which systemd-tmpfiles takes for a system not yet set up
    if (!how.direct && !write_file("/etc/machine-id", random_hex() + "\n")) {
        return fail("could not write \"/etc/machine-id\" in the environment of the install");
    }

    Stock stock{shared, how.online, prepared.any_computer};
    if (how.online && !(how.go_on && stock.renewed())) {
        if (auto renewed = stock.renew_index(); !renewed) {
            return fail(renewed.error());
        }
    }
    if (auto opened = stock.open(); !opened) {
        return fail(opened.error());
    }

    // On a live system some of pacman's hooks fail, with errors that read as the install's own, and none of them is
    // needed: started from an ISO, it has no kernel in /boot to build its initial ramdisks for, and its running
    // systemd cannot be reached from here. `--hookdir` takes the place of the configured directories, so they are
    // given again.
    std::vector<std::string> hooks{};
    if (how.direct) {
        const auto without = shared + "/hooks";
        fs::create_directories(without, failed);
        for (const auto hook : {"90-mkinitcpio-install"sv, "30-systemd-daemon-reload-system"sv, "30-systemd-daemon-reload-user"sv,
                 "35-systemd-enqueue-marked"sv}) {
            fs::create_symlink("/dev/null", fmt::format("{}/{}.hook", without, hook), failed);
        }
        for (auto& directory : words_of(run({"pacman-conf", "HookDir"}, {.quiet = true}).output)) {
            if (fs::is_directory(directory, failed)) {
                hooks.insert(hooks.end(), {"--hookdir", std::move(directory)});
            }
        }
        hooks.insert(hooks.end(), {"--hookdir", without});
    }

    // the keys first: the other packages may be signed with new ones
    std::vector<std::string> keyrings{"-Sp", "--needed"};
    keyrings.insert(keyrings.end(), kKeyrings.begin(), kKeyrings.end());
    if (auto obtained = stock.obtain(keyrings); !obtained) {
        return fail(obtained.error());
    }
    keyrings.erase(keyrings.begin());
    keyrings.insert(keyrings.begin(), {"pacman", "--noconfirm", "-S"});
    keyrings.insert(keyrings.end(), hooks.begin(), hooks.end());
    if (!run({"pacman-key", "--init"}, {.quiet = true}).ok() || !run(keyrings).ok() || !run({"pacman-key", "--populate"}, {.quiet = true}).ok()) {
        return fail("could not bring the keys of CachyOS's packages up to date");
    }

    // a root file system of this program's own is brought up to date as a whole
    const std::string upgrade{how.direct ? "" : "u"};
    std::vector<std::string> programs{kPrograms.begin(), kPrograms.end()};
    if (settings.boot_loader == "limine"sv) {
        // the picture of its menu, which the installer takes from here
        programs.emplace_back("cachyos-wallpapers");
    }
    std::vector<std::string> asked{fmt::format("-S{}p", upgrade), "--needed"};
    asked.insert(asked.end(), programs.begin(), programs.end());
    if (auto obtained = stock.obtain(asked); !obtained) {
        return fail(obtained.error());
    }
    std::vector<std::string> pacman{"pacman", "--noconfirm", "--needed", "-S" + upgrade};
    pacman.insert(pacman.end(), hooks.begin(), hooks.end());
    pacman.insert(pacman.end(), programs.begin(), programs.end());
    msg2("installing the programs the install calls");
    if (!run(pacman, {.show = true}).ok()) {
        return fail("pacman could not install the programs the install calls");
    }

    msg2("working out the packages");
    const auto lists = stock.package_lists(settings);
    if (!lists) {
        return fail(lists.error());
    }
    if (auto written = write_package_lists(settings, *lists, stock.index(), shared + "/net-profiles.toml"); !written) {
        return fail(written.error());
    }
    if (const auto problem = check_keyboard(settings, read_file("/usr/share/X11/xkb/rules/base.lst")); !problem.empty()) {
        return fail(problem);
    }
    // the kernel that installs takes them or not; with `any_computer` that is another one
    if (!prepared.any_computer) {
        if (const auto taken = check_options(settings, shared); !taken) {
            return fail(taken.error());
        }
    }
    const auto& firewall = settings.firewall;
    if (!firewall.allow.empty() || !firewall.deny.empty()) {
        std::vector<std::string> package{"-Sddp"};
        for (auto& name : firewall_packages(firewall, false)) {
            package.push_back(std::move(name));
        }
        if (auto obtained = stock.obtain(package); !obtained) {
            return fail(obtained.error());
        }
        const auto taken = firewall_names(settings, fmt::format("{}{}", shared, kPackages));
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
    if (auto rehearsed = stock.rehearse(settings); !rehearsed) {
        return fail(rehearsed.error());
    }
    if (auto finished = stock.finish(); !finished) {
        return fail(finished.error());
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

    if (auto used = use_repositories_on_disk(shared); !used) {
        return fail(used.error());
    }
    if (auto changed = change_tools(shared, prepared.settings.boot_loader == "refind"sv); !changed) {
        return fail(changed.error());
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
    if (!settings.root_mount_options.empty()) {
        config.partitions.back().mount_opts = options_for_install(settings.root_mount_options);
    }
    for (std::size_t i = 0; i < settings.partitions_to_format.size(); ++i) {
        // swap is only written down for the new system
        if (const auto& entry = settings.partitions_to_format[i]; !entry.is_swap()) {
            config.partitions.push_back({.name = target.also_formatted[i].device, .mountpoint = entry.mount, .size = "1G", .fs_name = entry.file_system, .type = PartitionType::Additional});
            if (!entry.mount_options.empty()) {
                config.partitions.back().mount_opts = options_for_install(entry.mount_options);
            }
        }
    }
    config.use_default_subvolumes = false;
    for (const auto& [name, mount] : subvolumes_of(settings)) {
        config.subvolumes.push_back({.subvolume = fmt::format("/{}", name), .mountpoint = mount});
    }
    config.hostname               = settings.host_name;
    config.locale                 = settings.locale;
    config.xkbmap                 = keyboard_of(settings).layouts;
    config.console_keymap         = console_keymap(settings.keymap, settings.keymap_variant);
    config.timezone               = settings.timezone;
    config.user_name              = settings.user_name;
    config.user_pass              = throwaway;
    config.root_pass              = throwaway;
    config.user_shell             = settings.user_shell;
    config.user_groups            = settings.user_groups;
    // the installer's library refuses a user outside `wheel`: taken out of it again once the system is installed
    if (!std::ranges::contains(config.user_groups, "wheel"sv)) {
        config.user_groups.emplace_back("wheel");
    }
    if (settings.user_without_password) {
        // as the graphical installer does: some login screens let its members in without asking
        config.user_groups.emplace_back("nopasswdlogin");
    }
    config.kernel                 = kernels;
    config.desktop           = desktop_names(settings);
    config.bootloader        = settings.boot_loader;
    config.autologin         = settings.autologin;
    config.carry_network     = false;
    // for Limine the installer would look for other systems itself, with a program that is not here; GRUB's own
    // default is left to it
    config.os_prober         = settings.boot_loader != "limine"sv;
    config.recovery          = installs_recovery(settings);
    config.hw_clock          = settings.hardware_clock == "local"sv ? "localtime" : "utc";
    config.chwd              = settings.install_drivers;
    config.net_profiles_url  = fmt::format("file://{}/net-profiles.toml", shared);
    config.pacman_conf       = fmt::format("{}{}", shared, kTargetConfiguration);
    if (!prepared.passphrase.empty() && settings.encrypt_root) {
        (settings.root_file_system == "zfs"sv ? config.zfs_passphrase : config.luks_passphrase) = prepared.passphrase;
    }
    if (std::ranges::contains(settings.scripts, "packages"sv, &Script::when)) {
        config.packages_hook = [&](const std::string& mountpoint) { return run_scripts(settings, "packages"sv, shared, mountpoint); };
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
