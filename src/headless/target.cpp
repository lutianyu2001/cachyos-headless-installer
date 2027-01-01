// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/target.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/run.hpp"
#include "headless/ssh_keys.hpp"
#include "headless/stock.hpp"

#include <fcntl.h>        // for open, O_RDONLY, O_EXCL, O_CLOEXEC
#include <sys/stat.h>     // for stat, S_ISBLK
#include <sys/statvfs.h>  // for statvfs
#include <sys/utsname.h>  // for uname
#include <unistd.h>       // for close, mkdtemp

#include <algorithm>   // for all_of, search, sort
#include <cctype>      // for isdigit, tolower
#include <cerrno>      // for errno, EBUSY
#include <cstdlib>     // for mkdtemp
#include <filesystem>  // for canonical, directory_iterator, exists, is_directory, remove_all
#include <fstream>     // for ifstream
#include <iterator>    // for istreambuf_iterator
#include <sstream>     // for istringstream

#include <fmt/format.h>
#include <fmt/ranges.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

constexpr auto kEspType = "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"sv;

// whether `text` holds `part`, whatever the case of the letters
auto holds_text(std::string_view text, std::string_view part) noexcept -> bool {
    const auto same = [](char left, char right) {
        return std::tolower(static_cast<unsigned char>(left)) == std::tolower(static_cast<unsigned char>(right));
    };
    return !std::ranges::search(text, part, same).empty() || part.empty();
}

// what one program prints about one device, empty when it prints nothing or fails
auto asked(std::vector<std::string> argv) noexcept -> std::string {
    return std::string{trimmed(run(argv, {.quiet = true}).output)};
}

auto is_block_device(const std::string& path) noexcept -> bool {
    struct stat info{};
    return ::stat(path.c_str(), &info) == 0 && S_ISBLK(info.st_mode);
}

// the device a setting names, as the kernel names it
auto partition(std::string_view name, const std::string& value) noexcept -> std::expected<std::string, std::string> {
    std::string link{value};
    if (const auto partuuid = "PARTUUID="sv; value.starts_with(partuuid)) {
        link = "/dev/disk/by-partuuid/"s + value.substr(partuuid.size());
    }
    std::error_code failed{};
    const auto device = fs::canonical(link, failed);
    if (failed || !is_block_device(device.string()) || asked({"lsblk", "-dno", "TYPE", device.string()}) != "part"sv) {
        return std::unexpected(fmt::format("`{}`: not a partition: {}", name, value));
    }
    return device.string();
}

// the mount points below a directory, the deepest first
auto mounted_below(const std::string& directory) noexcept -> std::vector<std::string> {
    std::vector<std::string> mounts{};
    std::istringstream table{read_file("/proc/self/mountinfo")};
    for (std::string line{}; std::getline(table, line);) {
        std::istringstream fields{line};
        std::string field{};
        // the fifth field is where it is mounted
        for (int i = 0; i < 5 && (fields >> field); ++i) { }
        if (field == directory || field.starts_with(directory + "/")) {
            mounts.push_back(field);
        }
    }
    std::ranges::sort(mounts, [](const std::string& left, const std::string& right) { return left.size() > right.size(); });
    return mounts;
}

// the pretty name of the system a mounted root file system holds, empty when it holds none
auto system_in(const std::string& mounted) noexcept -> std::string {
    for (const auto* release : {"/etc/os-release", "/@/etc/os-release"}) {
        for (const auto line : lines_of(read_file(mounted + release))) {
            if (auto name = line; name.starts_with("PRETTY_NAME="sv)) {
                name.remove_prefix("PRETTY_NAME="sv.size());
                if (name.size() >= 2 && name.front() == '"' && name.back() == '"') {
                    name = name.substr(1, name.size() - 2);
                }
                return std::string{name};
            }
        }
    }
    return {};
}

// The process that has a device mounted where this one does not see it, in a mount namespace of its own, as what was
// started in a chroot and never ended has. Empty when there is none.
auto mounted_by(const std::string& device) noexcept -> std::string {
    std::error_code failed{};
    for (fs::directory_iterator process{"/proc", failed}, end{}; !failed && process != end; process.increment(failed)) {
        const auto id = process->path().filename().string();
        if (!std::ranges::all_of(id, [](unsigned char letter) { return std::isdigit(letter) != 0; })) {
            continue;
        }
        const auto mounts = read_file(process->path().string() + "/mountinfo");
        for (const auto line : lines_of(mounts)) {
            // what is mounted comes second after the dash
            const auto dash = line.find(" - "sv);
            if (dash != std::string_view::npos && line.substr(dash).contains(fmt::format(" {} ", device))) {
                return fmt::format("\"{}\" (process {})", trimmed(read_file(process->path().string() + "/comm")), id);
            }
        }
    }
    return {};
}

// Why a partition cannot be formatted now, empty when it can.
auto in_use(const std::string& device) noexcept -> std::string {
    if (run({"findmnt", "-rn", "-S", device}, {.quiet = true}).ok()) {
        return fmt::format("\"{}\" is mounted: unmount it first", device);
    }
    for (const auto line : lines_of(read_file("/proc/swaps"))) {
        if (line.starts_with(device + " ") || line.starts_with(device + "\t")) {
            return fmt::format("\"{}\" is in use as swap", device);
        }
    }
    // an open encrypted partition, a part of a RAID or of a volume group
    std::error_code failed{};
    for (const auto& holder : fs::directory_iterator{fmt::format("/sys/class/block/{}/holders", device.substr(device.rfind('/') + 1)), failed}) {
        return fmt::format("\"{}\" is in use by \"{}\"", device, holder.path().filename().string());
    }
    // asked as the programs that format it ask: the kernel refuses whatever else uses it
    if (const int opened = ::open(device.c_str(), O_RDONLY | O_EXCL | O_CLOEXEC); opened >= 0) {
        ::close(opened);
    } else if (errno == EBUSY) {
        const auto process = mounted_by(device);
        return process.empty() ? fmt::format("\"{}\" is in use", device) : fmt::format("\"{}\" is still mounted for {}: end that process first", device, process);
    }
    return {};
}

// What a partition holds now, for whoever confirms: `directory` is free to mount it at.
auto held_by(const std::string& device, const std::string& directory) noexcept -> std::string {
    const auto type = asked({"blkid", "-p", "-s", "TYPE", "-o", "value", device});
    if (type.empty()) {
        return "no file system"s;
    }
    std::error_code failed{};
    fs::create_directory(directory, failed);
    auto holds = type;
    if (run({"mount", "-o", "ro", device, directory}, {.quiet = true}).ok()) {
        if (const auto system = system_in(directory); !system.empty()) {
            holds += ", " + system;
        }
        if (struct statvfs room{}; ::statvfs(directory.c_str(), &room) == 0) {
            const auto used = (room.f_blocks - room.f_bfree) * room.f_frsize;
            holds += used >> 30U != 0 ? fmt::format(", {:.1f} GiB used", static_cast<double>(used) / (1U << 30U)) : fmt::format(", {} MiB used", used >> 20U);
        }
        static_cast<void>(run({"umount", directory}));
    }
    return holds;
}

// The SSH host keys: the keys themselves, and on the other lines files that hold keys, named from where the
// settings file that sets them is.
auto ssh_keys_of(const Settings& settings) noexcept -> std::expected<std::string, std::string> {
    std::string keys{};
    bool in_key{false};
    for (const auto line : lines_of(settings.ssh_host_keys)) {
        if (line.contains("-----BEGIN "sv)) {
            in_key = true;
        }
        if (in_key) {
            keys += line;
            keys += '\n';
            if (line.contains("-----END "sv)) {
                in_key = false;
            }
            continue;
        }
        const auto named = trimmed(line);
        if (named.empty()) {
            continue;
        }
        const auto file = named.starts_with('/') ? std::string{named} : fmt::format("{}/{}", settings.ssh_host_keys_directory, named);
        std::error_code failed{};
        if (!fs::is_regular_file(file, failed)) {
            return std::unexpected(fmt::format("`ssh_host_keys`: no such file: {}", file));
        }
        keys += read_file(file);
        keys += '\n';
    }
    if (!settings.ssh_host_keys.empty() && !keys.contains("PRIVATE KEY-----"sv)) {
        return std::unexpected("`ssh_host_keys`: no private key in it"s);
    }
    return keys;
}

auto count(std::string_view text, std::string_view part) noexcept -> std::size_t {
    std::size_t found{};
    for (auto at = text.find(part); at != std::string_view::npos; at = text.find(part, at + part.size())) {
        ++found;
    }
    return found;
}

}  // namespace

WorkDirectory::WorkDirectory(std::string_view below) noexcept {
    auto pattern = fmt::format("{}/cachyos-headless-installer.XXXXXX", below);
    if (::mkdtemp(pattern.data()) != nullptr) {
        m_path = std::move(pattern);
    }
}

WorkDirectory::~WorkDirectory() {
    if (m_path.empty()) {
        return;
    }
    for (const auto& mount : mounted_below(m_path)) {
        static_cast<void>(run({"umount", "-l", mount}, {.quiet = true}));
    }
    // never through a mount that is still there, into somebody's files
    if (!mounted_below(m_path).empty()) {
        warning(fmt::format("could not unmount everything below \"{}\": it is left there", m_path));
        return;
    }
    std::error_code failed{};
    fs::remove_all(m_path, failed);
}

auto boot_entry(const Target& target, std::string_view loader) noexcept -> std::string {
    const auto entries = run({"efibootmgr", "-v"}, {.quiet = true}).output;
    for (const auto line : lines_of(entries)) {
        // Boot0001* CachyOS	HD(1,GPT,<PARTUUID>,...)/File(\EFI\cachyos\grubx64.efi)
        if (line.size() >= 8 && line.starts_with("Boot"sv) && holds_text(line, target.esp_partuuid) && holds_text(line, loader)) {
            const auto number = line.substr(4, 4);
            if (std::ranges::all_of(number, [](char ch) { return std::isxdigit(static_cast<unsigned char>(ch)) != 0; })) {
                return std::string{number};
            }
        }
    }
    return {};
}

auto inspect(Settings& settings) noexcept -> std::expected<Target, std::string> {
    const auto wrong = [](std::string text) { return std::unexpected(std::move(text)); };

    struct utsname machine{};
    if (::uname(&machine) != 0 || std::string_view{machine.machine} != "x86_64"sv) {
        return wrong(fmt::format("CachyOS is for x86_64, this computer is {}", machine.machine));
    }
    std::error_code failed{};
    if (!fs::is_directory("/sys/firmware/efi", failed)) {
        return wrong("this system was not started in UEFI mode"s);
    }
    for (const auto command : {"lsblk"sv, "findmnt"sv, "blkid"sv, "sfdisk"sv, "efibootmgr"sv, "mount"sv, "umount"sv, "tar"sv}) {
        if (!installed(command)) {
            return wrong(fmt::format("\"{}\" is not installed", command));
        }
    }

    Target target{};
    const bool zfs = settings.root_file_system == "zfs"sv;

    // ------------------------------------------------------------ the partitions
    auto root = partition("root"sv, settings.root);
    if (!root) {
        return wrong(std::move(root.error()));
    }
    auto esp = partition("esp"sv, settings.esp);
    if (!esp) {
        return wrong(std::move(esp.error()));
    }
    target.root_dev = std::move(*root);
    target.esp_dev  = std::move(*esp);
    if (target.root_dev == target.esp_dev) {
        return wrong("`root` and `esp` are the same partition"s);
    }
    target.disk_dev = "/dev/" + asked({"lsblk", "-dno", "PKNAME", target.root_dev});
    if (target.disk_dev != "/dev/" + asked({"lsblk", "-dno", "PKNAME", target.esp_dev})) {
        return wrong(fmt::format("\"{}\" and \"{}\" are on different disks", target.root_dev, target.esp_dev));
    }
    if (asked({"blkid", "-p", "-s", "TYPE", "-o", "value", target.esp_dev}) != "vfat"sv) {
        return wrong(fmt::format("\"{}\" is not an EFI system partition (no FAT file system)", target.esp_dev));
    }
    if (asked({"lsblk", "-dno", "PARTTYPE", target.esp_dev}) != kEspType) {
        return wrong(fmt::format("\"{}\" is not an EFI system partition (by its type in the partition table)", target.esp_dev));
    }
    if (auto problem = in_use(target.root_dev); !problem.empty()) {
        return wrong(std::move(problem));
    }
    for (const auto& entry : settings.partitions_to_format) {
        auto device = partition("partitions_to_format"sv, entry.partition);
        if (!device) {
            return wrong(std::move(device.error()));
        }
        if (*device == target.root_dev || *device == target.esp_dev || std::ranges::contains(target.also_formatted, *device, &AlsoFormatted::device)) {
            return wrong(fmt::format("`partitions_to_format`: \"{}\" is named twice", *device));
        }
        if (auto problem = in_use(*device); !problem.empty()) {
            return wrong(std::move(problem));
        }
        target.also_formatted.push_back({.device = *device, .partuuid = asked({"blkid", "-p", "-s", "PART_ENTRY_UUID", "-o", "value", *device}),
            .size = asked({"lsblk", "-dno", "SIZE", *device})});
    }

    if (zfs) {
        if (!run({"modinfo", "zfs"}, {.quiet = true}).ok() && !fs::is_directory("/sys/module/zfs", failed)) {
            return wrong("`root_file_system = \"zfs\"`: the system this runs on has no ZFS kernel module, which creates "
                         "the pool"s);
        }
        if (fs::is_directory(fmt::format("/proc/spl/kstat/zfs/{}", kPool), failed)) {
            return wrong(fmt::format("a ZFS pool named \"{}\" is in use on this system: export it first", kPool));
        }
    } else if (settings.encrypt_root && fs::exists(fmt::format("/dev/mapper/{}", kMapper), failed)) {
        return wrong(fmt::format("an encrypted device is open as \"{}\" on this system, the name the installer gives the "
                                 "new one",
            kMapper));
    }

    // another system's boot menu may name the file system by its UUID, so the new one keeps it
    if (settings.root_uuid.empty() && !zfs) {
        settings.root_uuid = asked({"blkid", "-p", "-s", "UUID", "-o", "value", target.root_dev});
        if (!is_uuid(settings.root_uuid)) {
            settings.root_uuid = std::string{trimmed(read_file("/proc/sys/kernel/random/uuid"))};
        }
    }
    target.root_uuid = settings.root_uuid;
    target.size      = asked({"lsblk", "-dno", "SIZE", target.root_dev});

    const WorkDirectory work{};
    if (!work.made()) {
        return wrong("could not make a directory under \"/run\": is this run as root?"s);
    }

    target.holds = held_by(target.root_dev, work.path() + "/old");
    for (auto& formatted : target.also_formatted) {
        formatted.holds = held_by(formatted.device, work.path() + "/old");
    }

    auto keys = ssh_keys_of(settings);
    if (!keys) {
        return wrong(std::move(keys.error()));
    }
    target.ssh_keys = std::move(*keys);
    auto authorized = authorized_keys(settings.ssh_authorized_keys, settings.ssh_authorized_keys_directory);
    if (!authorized) {
        return wrong(std::move(authorized.error()));
    }
    target.authorized_keys = std::move(*authorized);
    if (settings.copy_network_connections) {
        target.connections = saved_connections(settings.user_name);
    }

    // Where each boot loader goes in the EFI system partition, and what else it owns there. Only GRUB reads the
    // kernels from the root partition; the others keep them in the EFI system partition, which then has to hold
    // them. All but rEFInd also put themselves where the firmware looks when it has no entry.
    target.fallback = "./EFI/Boot/bootx64.efi";
    if (settings.boot_loader == "grub"sv) {
        target.loader = R"(\EFI\cachyos\grubx64.efi)";
        target.own    = {"./EFI/cachyos/*"};
    } else if (settings.boot_loader == "systemd-boot"sv) {
        target.loader       = R"(\EFI\systemd\systemd-bootx64.efi)";
        target.own          = {"./EFI/systemd/*", "./EFI/Linux/*", "./loader/*"};
        target.kernel_space = 100;
    } else if (settings.boot_loader == "refind"sv) {
        target.loader       = R"(\EFI\refind\refind_x64.efi)";
        target.own          = {"./EFI/refind/*", "./EFI/tools/*", "./refind_linux.conf"};
        target.kernel_space = 100;
        target.fallback.clear();
    } else {
        target.loader       = R"(\EFI\limine\limine_x64.efi)";
        target.own          = {"./EFI/limine/*", "./limine*"};
        target.kernel_space = 200;
    }
    if (!target.fallback.empty()) {
        target.own.push_back(target.fallback);
    }
    target.own.insert(target.own.end(), {"./vmlinuz-linux-cachyos*", "./initramfs-linux-cachyos*", "./*-ucode.img"});
    if (installs_recovery(settings)) {
        target.own.emplace_back("./EFI/Linux/cachyos-recovery.efi*");
        target.recovery_space = 80;
    }

    if (target.kernel_space != 0 || target.recovery_space != 0) {
        const auto mounted = work.path() + "/esp";
        fs::create_directory(mounted, failed);
        if (!mount_esp(target.esp_dev, mounted)) {
            return wrong(fmt::format("could not mount \"{}\" to see how much room it has", target.esp_dev));
        }
        struct statvfs room{};
        const bool measured = ::statvfs(mounted.c_str(), &room) == 0;
        // one that is there is replaced
        const int recovery = fs::exists(mounted + "/EFI/Linux/cachyos-recovery.efi", failed) ? 0 : target.recovery_space;
        static_cast<void>(run({"umount", mounted}));
        const auto free = measured ? (room.f_bavail * room.f_frsize) >> 20U : 0;
        const auto need = static_cast<unsigned long>(target.kernel_space) * settings.kernels.size();
        if (free >= need && free < need + static_cast<unsigned long>(recovery)) {
            return wrong(fmt::format("\"{}\" has {} MiB free; CachyOS's recovery image takes about {} MiB there{}: "
                                     "`excluded_packages = [\"{}\"]` leaves it out",
                target.esp_dev, free, recovery, need == 0 ? ""s : fmt::format(", beside about {} MiB of kernels", need), kRecovery));
        }
        if (free < need) {
            return wrong(fmt::format("\"{}\" has {} MiB free; {} keeps the kernels there, about {} MiB: "
                                     "`boot_loader = \"grub\"` does not",
                target.esp_dev, free, settings.boot_loader, need));
        }
    }

    target.esp_partuuid = asked({"blkid", "-p", "-s", "PART_ENTRY_UUID", "-o", "value", target.esp_dev});
    target.entry        = boot_entry(target, target.loader);
    // the entry of a boot loader that the system on the partition had, and the new one does not replace
    if (settings.boot_loader != "grub"sv) {
        target.stale = boot_entry(target, R"(\EFI\cachyos\grubx64.efi)");
    }
    return target;
}

auto mount_esp(const std::string& device, const std::string& directory) noexcept -> bool {
    if (run({"mount", "-o", "ro", "-t", "vfat", device, directory}, {.quiet = true}).ok()) {
        return true;
    }
    // A file system that is mounted for writing is mounted a second time only for writing too: this place alone is
    // then made one for reading.
    return run({"mount", "-t", "vfat", device, directory}).ok() && run({"mount", "-o", "remount,bind,ro", directory}).ok();
}

auto on_this_computer(const Settings& settings) noexcept -> bool {
    return partition("root"sv, settings.root).has_value() && partition("esp"sv, settings.esp).has_value()
        && std::ranges::all_of(settings.partitions_to_format, [](const PartitionToFormat& entry) { return partition("partitions_to_format"sv, entry.partition).has_value(); });
}

auto system_named(const Settings& settings) noexcept -> std::string {
    std::string kernels{};
    for (const auto& kernel : settings.kernels) {
        kernels += fmt::format("{}{}", kernels.empty() ? "" : ", ", kernel);
    }
    auto desktops = settings.desktops.front();
    for (std::size_t i = 1; i < settings.desktops.size(); ++i) {
        desktops += fmt::format("{}{}", i == 1 ? " (at first; also " : ", ", settings.desktops[i]);
    }
    desktops += settings.desktops.size() > 1 ? ")" : "";
    return fmt::format("desktop {}, {}, {}, {}, host {}, user {} ({})", desktops, kernels, settings.locale, settings.timezone,
        settings.host_name, settings.user_name, settings.user_shell);
}

void show_scripts(const Settings& settings) noexcept {
    for (const auto& [when, text] : {std::pair{"download"sv, "on this system, after the download"sv},
             std::pair{"packages"sv, "in the new system, once its packages are installed"sv}, std::pair{"end"sv, "in the new system, at the end"sv}}) {
        for (const auto& script : settings.scripts) {
            if (script.when == when) {
                msg2(fmt::format("script run {}: \"{}\"", text, script.run));
            }
        }
    }
}

void show_plan(const Settings& settings, const Target& target) noexcept {
    msg2(fmt::format("format and install onto: {} ({}, now: {})", target.root_dev, target.size, target.holds));
    msg2(fmt::format("as: {}{}", settings.root_file_system, settings.encrypt_root ? ", encrypted" : ""));
    std::string others{};
    for (std::size_t i = 0; i < settings.partitions_to_format.size(); ++i) {
        const auto& entry     = settings.partitions_to_format[i];
        const auto& formatted = target.also_formatted[i];
        msg2(fmt::format("format too: {} ({}, now: {})", formatted.device, formatted.size, formatted.holds));
        msg2(entry.file_system == "encrypted-swap"sv ? "as: swap, encrypted with a new key at each start"s
                : entry.is_swap()                    ? "as: swap"s
                                                     : fmt::format("as: {}, for \"{}\"{}", entry.file_system, entry.mount, settings.encrypt_root ? ", not encrypted" : ""));
        const auto disk = "/dev/" + asked({"lsblk", "-dno", "PKNAME", formatted.device});
        if (disk != target.disk_dev && !others.contains(fmt::format("\"{}\"", disk))) {
            others += fmt::format(" and on \"{}\"", disk);
        }
    }
    msg2(fmt::format("boot loader ({}) into: {} (EFI system partition){}{}", settings.boot_loader, target.esp_dev,
        target.kernel_space != 0 ? ", with the kernels" : "",
        target.fallback.empty() ? "" : ", and as \"EFI/Boot/bootx64.efi\""));
    if (target.recovery_space != 0) {
        msg2(fmt::format("CachyOS's recovery image into: {}, about {} MiB", target.esp_dev, target.recovery_space));
    }
    if (!target.stale.empty()) {
        warning(fmt::format("the firmware's entry Boot{0} starts the GRUB of the system that is there now, which the "
                            "install leaves without a system: remove the entry afterwards with `efibootmgr -b {0} -B`",
            target.stale));
    }
    std::string entry_plan{};
    if (settings.boot_entry == "none"sv) {
        entry_plan = "none is added or changed";
    } else if (settings.boot_entry == "first"sv) {
        entry_plan = "CachyOS becomes the first in the boot order";
    } else if (target.entry.empty()) {
        entry_plan = "one is added, last in the boot order";
    } else {
        entry_plan = fmt::format("Boot{} is there already, the boot order stays", target.entry);
    }
    msg2(fmt::format("boot entry of the firmware: {}", entry_plan));
    if (settings.list_other_systems) {
        msg2("the boot menu also lists the other systems of this computer");
    }
    msg2(fmt::format("left as it is: everything else on \"{}\"{}", target.disk_dev, others));

    msg2(fmt::format("the system: {}", system_named(settings)));
    if (!settings.package_lists.empty()) {
        msg2(fmt::format("its packages by: {}", settings.package_lists));
    }
    if (!settings.install_drivers) {
        msg2("drivers for this computer's hardware: none are added");
    }
    if (settings.user_without_password) {
        msg2(fmt::format("\"{}\" has no password: nothing asks for one, \"sudo\" neither", settings.user_name));
    }
    if (settings.copy_network_connections) {
        std::string names{};
        for (const auto& connection : target.connections) {
            names += fmt::format("{}\"{}\"", names.empty() ? "" : ", ", connection.name);
        }
        msg2(fmt::format("network connections taken along: {}", names.empty() ? "none, NetworkManager has none saved on this system" : names));
    }
    const auto ssh_ports = ssh_ports_of(settings);
    const auto firewall  = with_ssh_ports(settings.firewall, ssh_ports);
    if (firewall.program == "none"sv) {
        msg2("firewall: none");
    } else {
        msg2(fmt::format("firewall: {}, which {} a connection that no rule is about", firewall.program,
            firewall.incoming == "allow"sv ? "lets in" : "refuses"));
        for (const auto& rule : firewall.allow) {
            msg2(fmt::format("  lets in: {}", describe(rule)));
        }
        for (const auto& rule : firewall.deny) {
            msg2(fmt::format("  refuses: {}", describe(rule)));
        }
    }
    if (!settings.keyring.empty()) {
        msg2(fmt::format("passwords that programs save: in \"{}\", those of KDE's programs too", settings.keyring));
    }
    if (!settings.system_log_max_size.empty()) {
        msg2(fmt::format("system log: at most {}", settings.system_log_max_size));
    }
    if (settings.save_kernel_crash_logs) {
        msg2("kernel crash logs: kept in the firmware's memory, saved to the disk at the next start");
    }
    if (!target.ssh_keys.empty()) {
        msg2(fmt::format("SSH host keys: the {} given", count(target.ssh_keys, "-----BEGIN "sv)));
    }
    if (!ssh_ports.empty()) {
        std::string ports{};
        for (const auto& server : ssh_ports) {
            ports += fmt::format("{}{} {}", ports.empty() ? "" : ", another on ", server.size() == 1 ? "port" : "ports", fmt::join(server, " and "));
        }
        const auto keys = count(target.authorized_keys, "\n"sv);
        msg2(fmt::format("SSH server, started with the computer: on {}{}", ports,
            keys == 0 ? ""s : fmt::format("; \"{}\" may log in with {} public {}", settings.user_name, keys, keys == 1 ? "key" : "keys")));
    }
    show_scripts(settings);
}

}  // namespace headless
