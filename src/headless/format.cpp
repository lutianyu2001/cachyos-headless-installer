// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/format.hpp"
#include "headless/file_system.hpp"
#include "headless/files.hpp"
#include "headless/run.hpp"

#include <unistd.h>  // for symlink

#include <algorithm>   // for any_of
#include <chrono>      // for milliseconds
#include <filesystem>  // for exists, is_symlink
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

// What a partition holds is looked up in udev's records: this has it read the partition again, and waits until
// it has.
void reread(const std::string& device) noexcept {
    const auto name = device.substr(device.rfind('/') + 1);
    static_cast<void>(write_file(fmt::format("/sys/class/block/{}/uevent", name), "change\n"));
    static_cast<void>(run({"udevadm", "settle", "--timeout=30"}, {.quiet = true}));
}

// The link by which a device is named lastingly. udev makes it; where it has not after a while (no rule of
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

// The pool and its datasets as CachyOS's installer makes them, the pool named by the partition's lasting name.
auto make_pool(const Prepared& prepared) noexcept -> std::expected<void, std::string> {
    const auto& settings = prepared.settings;
    std::error_code failed{};
    if (!fs::exists("/etc/hostid", failed)) {
        static_cast<void>(run({"zgenhostid"}));
    }
    const auto partuuid = value_of(prepared.target.root_dev, "PART_ENTRY_UUID");
    lasting_name("by-partuuid", partuuid, prepared.target.root_dev);

    // under /mnt, so that no dataset is mounted over a directory of the system this runs on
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
    // a directory that the settings mount something else at gets no dataset, which would be mounted over it
    std::vector<std::string> taken{};
    for (const auto& entry : settings.partitions_to_format) {
        if (!entry.is_swap()) {
            taken.push_back(entry.mount);
        }
    }
    for (const auto entry : lines_of(settings.fstab)) {
        if (const auto words = words_of(entry); words.size() >= 2 && !words[0].starts_with('#')) {
            taken.push_back(words[1]);
        }
    }
    for (const auto& dataset : {Dataset{"ROOT"sv, "none"sv, "off"sv}, Dataset{"ROOT/cos"sv, "none"sv, "off"sv},
             Dataset{"ROOT/cos/root"sv, "/"sv, "noauto"sv}, Dataset{"ROOT/cos/home"sv, "/home"sv, "on"sv},
             Dataset{"ROOT/cos/varcache"sv, "/var/cache"sv, "on"sv}, Dataset{"ROOT/cos/varlog"sv, "/var/log"sv, "on"sv}}) {
        if (dataset.mounts == "on"sv && std::ranges::any_of(taken, [&](const std::string& mount) { return is_within(dataset.where, mount); })) {
            continue;
        }
        if (!run({"zfs", "create", "-o", "compression=lz4", "-o", fmt::format("canmount={}", dataset.mounts), "-o",
                    fmt::format("mountpoint={}", dataset.where), fmt::format("{}/{}", kPool, dataset.name)},
                {.show = true})
                 .ok()) {
            return std::unexpected(fmt::format("could not create the ZFS dataset \"{}\"", dataset.name));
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
    // mkfs refuses a UUID that a file system already has, the old one on this very partition included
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
    if (zfs) {
        if (auto pool = make_pool(prepared); !pool) {
            return pool;
        }
    } else if (!make_file_system(settings.root_file_system, target, uuid)) {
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

    for (std::size_t i = 0; i < settings.partitions_to_format.size(); ++i) {
        const auto& entry  = settings.partitions_to_format[i];
        const auto& device = prepared.target.also_formatted[i].device;
        if (!run({"wipefs", "-aq", device}, {.show = true}).ok()) {
            return failed_at(fmt::format("`wipefs` on \"{}\"", device));
        }
        // the swap area is made anew at each start, and nothing else may be found there
        if (entry.file_system == "encrypted-swap"sv) {
            reread(device);
            continue;
        }
        const auto own_uuid = new_uuid();
        if (!make_file_system(entry.file_system, device, own_uuid, entry.label)) {
            return failed_at(fmt::format("{} on \"{}\"", entry.file_system, device));
        }
        reread(device);
        lasting_name("by-uuid", own_uuid, device);
    }
    return {};
}

}  // namespace headless
