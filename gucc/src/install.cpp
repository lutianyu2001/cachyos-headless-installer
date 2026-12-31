// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: base is installed before the other packages; the mirrors are not
// ranked; takes a pacman.conf that is made already.

#include "gucc/install.hpp"
#include "gucc/error.hpp"
#include "gucc/file_utils.hpp"
#include "gucc/fs_utils.hpp"
#include "gucc/initcpio.hpp"
#include "gucc/io_utils.hpp"
#include "gucc/locale.hpp"
#include "gucc/repos.hpp"
#include "gucc/string_utils.hpp"
#include "gucc/systemd_services.hpp"
#include "gucc/zfs.hpp"

#include <array>       // for array
#include <filesystem>  // for exists, remove
#include <ranges>      // for ranges::*
#include <span>        // for span
#include <string>      // for string

#include <fmt/compile.h>
#include <spdlog/spdlog.h>

using namespace std::string_view_literals;

namespace {

static constexpr auto kTargetPacmanConf = "/tmp/cachyos-installer-pacman.conf"sv;
constexpr auto kBasePackage             = "base"sv;

// pacstrap carries only the arch mirrorlist over
constexpr std::array kRankedMirrorlists{"cachyos-mirrorlist"sv, "cachyos-v3-mirrorlist"sv, "cachyos-v4-mirrorlist"sv};

// cleanup for pacman conf..
struct RemoveOnExit final {
    explicit RemoveOnExit(std::string_view file) noexcept : path(file) { }
    RemoveOnExit(const RemoveOnExit&)            = delete;
    RemoveOnExit& operator=(const RemoveOnExit&) = delete;
    ~RemoveOnExit() {
        std::error_code ec{};
        std::filesystem::remove(path, ec);
    }
    std::string_view path;
};

constexpr std::array kZfsServices{"zfs.target"sv, "zfs-import-cache"sv, "zfs-mount"sv, "zfs-import.target"sv};

auto copy_zfs_cachefile(std::string_view mountpoint) noexcept -> gucc::Result<void> {
    const auto& zfs_source = gucc::fs::utils::get_mountpoint_source(mountpoint);
    if (zfs_source.empty()) {
        return gucc::make_error(gucc::ErrorCode::NotFound, FMT_COMPILE("no ZFS source for mountpoint '{}'"), mountpoint);
    }

    // Extract pool name
    const auto slash_pos  = zfs_source.find('/');
    const auto& pool_name = (slash_pos != std::string::npos)
        ? zfs_source.substr(0, slash_pos)
        : zfs_source;

    if (auto res = gucc::fs::zpool_set_property("cachefile=/etc/zfs/zpool.cache"sv, pool_name); !res) {
        return res;
    }
    if (auto res = gucc::file_utils::create_directories(gucc::utils::target_path(mountpoint, "/etc/zfs"sv)); !res) {
        return res;
    }

    static constexpr auto cache_src = "/etc/zfs/zpool.cache"sv;
    return gucc::file_utils::copy_file(cache_src, gucc::utils::target_path(mountpoint, cache_src));
}

}  // namespace

namespace gucc::install {

auto install_base(const InstallConfig& config) noexcept -> Result<void> {
    const auto& mountpoint = config.mountpoint;

    // Validate required fields
    if (config.keymap.empty()) {
        return make_error(ErrorCode::InvalidArgument, "keymap must not be empty");
    }
    if (config.mountpoint.empty()) {
        return make_error(ErrorCode::InvalidArgument, "mountpoint must not be empty");
    }

    // 1. Create obligatory directories on target
    if (auto res = file_utils::create_directories(utils::target_path(mountpoint, "/etc"sv)); !res) {
        return res;
    }
    // where it is a subvolume of its own it is there already, with the mode of any new directory
    if (const std::filesystem::path var_tmp{utils::target_path(mountpoint, "/var/tmp"sv)}; std::filesystem::exists(var_tmp)) {
        std::error_code ec{};
        std::filesystem::permissions(var_tmp, std::filesystem::perms::all | std::filesystem::perms::sticky_bit, ec);
        if (ec) {
            return make_error(ErrorCode::FileIo, FMT_COMPILE("cannot set the mode of '{}': {}"), var_tmp.string(), ec.message());
        }
    }

    // 2. Set console keymap (needed for mkinitcpio hook)
    spdlog::info("Setting up vconsole");
    if (auto res = gucc::locale::set_keymap(config.keymap, mountpoint); !res) {
        return res;
    }

    // 3. Create pacman.conf for target pacstrap
    const RemoveOnExit target_pacman_conf{kTargetPacmanConf};
    if (auto res = config.pacman_conf.empty() ? gucc::repos::create_target_pacman_config(config.pacman_conf_base, kTargetPacmanConf)
                                              : file_utils::copy_file(config.pacman_conf, kTargetPacmanConf);
        !res) {
        return res;
    }
    // NOTE: workaround to generate the initramfs once
    if (auto res = gucc::initcpio::install_deferral_hook(mountpoint); !res) {
        return res;
    }
    // The install scripts of other packages count on what the package base brings (`vercmp`, /etc/os-release), which is
    // there only once a transaction has ended: base gets one of its own.
    if (!gucc::utils::run_pacstrap(mountpoint, kBasePackage, kTargetPacmanConf, config.hostcache)) {
        return make_error(ErrorCode::SubprocessFailed, "pacstrap failed");
    }
    const auto others = utils::make_split_view(config.packages, ' ')
        | std::ranges::views::filter([](std::string_view name) { return name != kBasePackage; })
        | std::ranges::to<std::vector<std::string_view>>();
    if (!others.empty() && !gucc::utils::run_pacstrap(mountpoint, utils::join(others, ' '), kTargetPacmanConf, config.hostcache)) {
        return make_error(ErrorCode::SubprocessFailed, "pacstrap failed");
    }

    // 4. Copy host files into target
    const FileCopyEntry generated_pacman_conf{.source = std::string{kTargetPacmanConf}, .destination = "/etc/pacman.conf"};
    const auto ranked_mirrorlists = kRankedMirrorlists | std::ranges::views::transform([&config](std::string_view name) {
        return FileCopyEntry{
            .source      = fmt::format(FMT_COMPILE("{}/{}"), config.mirrorlist_dir, name),
            .destination = fmt::format(FMT_COMPILE("/etc/pacman.d/{}"), name),
            .optional    = true,
        };
    });
    for (const FileCopyEntry& entry : std::ranges::views::concat(std::ranges::views::single(generated_pacman_conf), ranked_mirrorlists, config.host_files_to_copy)) {
        if (std::error_code ec{}; entry.optional && !std::filesystem::exists(entry.source, ec)) {
            spdlog::info("{} not found on the host, keeping the packaged one", entry.source);
            continue;
        }
        if (auto res = file_utils::copy_file(entry.source, utils::target_path(mountpoint, entry.destination)); !res) {
            return res;
        }
    }

    // For a ZFS root, copy host id to bundle with initramfs
    if (config.is_zfs) {
        if (auto res = gucc::fs::copy_hostid_to_target(mountpoint); !res) {
            return res;
        }
    }

    // 5. Configure mkinitcpio
    const auto initcpio_path = utils::target_path(mountpoint, "/etc/mkinitcpio.conf"sv);
    if (auto res = gucc::initcpio::setup_initcpio_config(initcpio_path, config.initcpio_config); !res) {
        return res;
    }

    // 6. Enable required ZFS services, then the ones from config
    const auto zfs_services = config.is_zfs ? std::span{kZfsServices} : std::span<const std::string_view>{};
    for (const std::string_view service_name : std::ranges::views::concat(zfs_services, config.services_to_enable)) {
        if (auto res = gucc::services::enable_systemd_service(service_name, mountpoint); !res) {
            return res;
        }
    }

    // 7. ZFS-specific: copy zpool cachefile
    if (config.is_zfs) {
        return copy_zfs_cachefile(mountpoint);
    }
    return {};
}

}  // namespace gucc::install
