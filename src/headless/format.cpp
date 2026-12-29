// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/format.hpp"
#include "headless/files.hpp"
#include "headless/run.hpp"

#include <sys/utsname.h>  // for uname
#include <unistd.h>       // for symlink

#include <algorithm>   // for contains
#include <charconv>    // for from_chars
#include <chrono>      // for milliseconds
#include <filesystem>  // for directory_iterator, exists, is_symlink
#include <thread>      // for sleep_for
#include <vector>      // for vector

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

auto mapped() noexcept -> std::string {
    return fmt::format("/dev/mapper/{}", kMapper);
}

auto value_of(const std::string& device, const char* tag) noexcept -> std::string {
    return std::string{trimmed(run({"blkid", "-p", "-s", tag, "-o", "value", device}, {.quiet = true}).output)};
}

// What a partition holds is looked up in `udev`'s records: this has it read the partition again, and waits until
// it has.
void reread(const std::string& device) noexcept {
    const auto name = device.substr(device.rfind('/') + 1);
    static_cast<void>(write_file(fmt::format("/sys/class/block/{}/uevent", name), "change\n"));
    static_cast<void>(run({"udevadm", "settle", "--timeout=30"}, {.quiet = true}));
}

// The link by which a device is named lastingly. `udev` makes it; where it has not after a while (no rule of
// this system covers the device), this does, so that the boot menu does not name the partition by its device.
void lasting_name(const std::string& directory, const std::string& name, const std::string& device) noexcept {
    const auto link = fmt::format("/dev/disk/{}/{}", directory, name);
    std::error_code failed{};
    for (int waited = 0; waited < 20; ++waited) {
        if (fs::exists(link, failed) || fs::is_symlink(link, failed)) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{250});
    }
    fs::create_directories(fmt::format("/dev/disk/{}", directory), failed);
    static_cast<void>(::symlink(device.c_str(), link.c_str()));
}

// `lts_6.12.conf` as two numbers
auto version_of(std::string_view text) noexcept -> std::pair<int, int> {
    int major{};
    int minor{};
    const auto dot = text.find('.');
    std::from_chars(text.data(), text.data() + std::min(dot, text.size()), major);
    if (dot != std::string_view::npos) {
        const auto rest = text.substr(dot + 1);
        std::from_chars(rest.data(), rest.data() + rest.size(), minor);
    }
    return {major, minor};
}

// `mkfs.xfs` turns on features that an older kernel does not mount, and the kernel running now is the one that
// mounts the partition for the install: the features of the newest long-term kernel that is not newer than it.
auto xfs_preset() noexcept -> std::string {
    struct utsname system{};
    if (::uname(&system) != 0) {
        return {};
    }
    const auto running = version_of(system.release);
    std::pair<int, int> best{};
    std::string preset{};
    std::error_code failed{};
    for (const auto& entry : fs::directory_iterator{"/usr/share/xfsprogs/mkfs", failed}) {
        const auto name = entry.path().filename().string();
        if (!name.starts_with("lts_"sv) || !name.ends_with(".conf"sv)) {
            continue;
        }
        const auto version = version_of(std::string_view{name}.substr(4, name.size() - 9));
        if (version <= running && version > best) {
            best   = version;
            preset = entry.path().string();
        }
    }
    return preset;
}

// The pool and its datasets as CachyOS's installer makes them, the pool named by the partition's lasting name.
auto make_pool(const Prepared& prepared) noexcept -> std::expected<void, std::string> {
    const auto& settings = prepared.settings;
    std::error_code failed{};
    if (!fs::exists("/etc/hostid", failed)) {
        static_cast<void>(run({"zgenhostid"}));
    }
    const auto partuuid = value_of(prepared.target.root_dev, "PART_ENTRY_UUID");
    lasting_name("by-partuuid", partuuid, prepared.target.root_dev);

    // under `/mnt`, so that no dataset is mounted over a directory of the system this runs on
    std::vector<std::string> create{"zpool", "create", "-f", "-R", "/mnt", "-o", "ashift=12", "-o", "autotrim=on",
        "-O", "mountpoint=none", "-O", "acltype=posixacl", "-O", "atime=off", "-O", "relatime=off", "-O", "xattr=sa",
        "-O", "normalization=formD"};
    if (settings.encrypt_root) {
        create.insert(create.end(), {"-O", "encryption=aes-256-gcm", "-O", "keyformat=passphrase"});
    }
    // GRUB (2.16) reads its kernels from the pool, and cannot read one that holds large dnodes
    if (settings.boot_loader != "grub"sv) {
        create.insert(create.end(), {"-O", "dnodesize=auto"});
    }
    create.insert(create.end(), {std::string{kPool}, fmt::format("/dev/disk/by-partuuid/{}", partuuid)});
    if (!run(create, {.input = prepared.passphrase + "\n", .show = true}).ok()) {
        return std::unexpected("could not create the ZFS pool"s);
    }
    struct Dataset {
        std::string_view name;
        std::string_view where;
        std::string_view mounts;
    };
    // a directory that the settings' `fstab` mounts gets no dataset, which would be mounted over it
    std::vector<std::string> taken{};
    for (const auto entry : lines_of(settings.fstab)) {
        if (const auto words = words_of(entry); words.size() >= 2 && !words[0].starts_with('#')) {
            taken.push_back(words[1]);
        }
    }
    for (const auto& dataset : {Dataset{"ROOT"sv, "none"sv, "off"sv}, Dataset{"ROOT/cos"sv, "none"sv, "off"sv},
             Dataset{"ROOT/cos/root"sv, "/"sv, "noauto"sv}, Dataset{"ROOT/cos/home"sv, "/home"sv, "on"sv},
             Dataset{"ROOT/cos/varcache"sv, "/var/cache"sv, "on"sv}, Dataset{"ROOT/cos/varlog"sv, "/var/log"sv, "on"sv}}) {
        if (dataset.mounts == "on"sv && std::ranges::contains(taken, dataset.where)) {
            continue;
        }
        if (!run({"zfs", "create", "-o", "compression=lz4", "-o", fmt::format("canmount={}", dataset.mounts), "-o",
                    fmt::format("mountpoint={}", dataset.where), fmt::format("{}/{}", kPool, dataset.name)},
                {.show = true})
                 .ok()) {
            return std::unexpected(fmt::format("could not create the ZFS dataset `{}`", dataset.name));
        }
    }
    if (!run({"zpool", "set", fmt::format("bootfs={}/ROOT/cos/root", kPool), std::string{kPool}}, {.show = true}).ok()
        || !run({"zpool", "export", std::string{kPool}}, {.show = true}).ok()) {
        return std::unexpected("could not finish the ZFS pool"s);
    }
    return {};
}

}  // namespace

void release(const Settings& settings) noexcept {
    if (run({"mountpoint", "-q", "/mnt"}).ok()) {
        static_cast<void>(run({"umount", "-R", "/mnt"}, {.show = true}));
    }
    std::error_code failed{};
    if (settings.root_file_system == "zfs"sv) {
        if (fs::is_directory(fmt::format("/proc/spl/kstat/zfs/{}", kPool), failed)) {
            static_cast<void>(run({"zpool", "export", std::string{kPool}}, {.show = true}));
        }
    } else if (fs::exists(mapped(), failed)) {
        static_cast<void>(run({"cryptsetup", "close", std::string{kMapper}}, {.show = true}));
    }
}

auto format(const Prepared& prepared) noexcept -> std::expected<void, std::string> {
    const auto& settings = prepared.settings;
    const auto& root_dev = prepared.target.root_dev;
    const bool zfs       = settings.root_file_system == "zfs"sv;
    const auto failed_at = [](std::string_view step) { return std::unexpected(fmt::format("formatting failed: {}", step)); };

    release(settings);
    // `mkfs` refuses a UUID that a file system already has, the old one on this very partition included
    if (!run({"wipefs", "-aq", root_dev}, {.show = true}).ok()) {
        return failed_at("`wipefs`");
    }
    std::string target{root_dev};
    if (settings.encrypt_root && !zfs) {
        const auto passphrase = prepared.passphrase + "\n";
        if (!run({"cryptsetup", "-q", "--type", "luks2", "luksFormat", root_dev}, {.input = passphrase, .show = true}).ok()) {
            return failed_at("`cryptsetup luksFormat`");
        }
        reread(root_dev);
        if (!run({"cryptsetup", "open", "--type", "luks2", root_dev, std::string{kMapper}}, {.input = passphrase, .show = true}).ok()) {
            return failed_at("`cryptsetup open`");
        }
        target = mapped();
    }
    const auto& uuid = settings.root_uuid;
    Outcome made{};
    if (settings.root_file_system == "btrfs"sv) {
        made = run({"mkfs.btrfs", "-q", "-f", "-U", uuid, target}, {.show = true});
    } else if (settings.root_file_system == "ext4"sv) {
        made = run({"mkfs.ext4", "-q", "-F", "-U", uuid, target}, {.show = true});
    } else if (settings.root_file_system == "xfs"sv) {
        std::vector<std::string> mkfs{"mkfs.xfs", "-q", "-f"};
        if (const auto preset = xfs_preset(); !preset.empty()) {
            mkfs.insert(mkfs.end(), {"-c", fmt::format("options={}", preset)});
        }
        mkfs.insert(mkfs.end(), {"-m", fmt::format("uuid={}", uuid), target});
        made = run(mkfs, {.show = true});
    } else if (settings.root_file_system == "f2fs"sv) {
        made = run({"mkfs.f2fs", "-q", "-f", "-U", uuid, target}, {.show = true});
    } else {
        if (auto pool = make_pool(prepared); !pool) {
            return pool;
        }
        made.status = 0;
    }
    if (!made.ok()) {
        return failed_at(fmt::format("`mkfs.{}`", settings.root_file_system));
    }
    reread(target == root_dev ? root_dev : target);

    lasting_name("by-uuid", value_of(prepared.target.esp_dev, "UUID"), prepared.target.esp_dev);
    if (!zfs) {
        lasting_name("by-uuid", uuid, target);
    }
    if (target != root_dev) {
        lasting_name("by-uuid", value_of(root_dev, "UUID"), root_dev);
        if (!run({"cryptsetup", "close", std::string{kMapper}}, {.show = true}).ok()) {
            return failed_at("`cryptsetup close`");
        }
    }
    return {};
}

}  // namespace headless
