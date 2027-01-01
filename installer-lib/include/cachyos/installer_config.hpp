// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: added `post_install_hook`, `net_profiles_url`, `pacman_conf`,
// `recovery`, the mount options of a partition and the parameter `assume_headless`.

#ifndef INSTALLER_CONFIG_HPP
#define INSTALLER_CONFIG_HPP

#include "cachyos/export.hpp"

#include "cachyos/config.hpp"

#include <cstdint>      // for int32_t
#include <expected>     // for expected
#include <functional>   // for function
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

CACHYOS_INSTALLER_EXPORT_BEGIN

namespace cachyos::installer {

/// Valid partition types.
enum class PartitionType : std::uint8_t {
    Root,
    Boot,
    Additional
};

/// Converts a string to PartitionType.
/// @param type_str The string representation of the partition type.
/// @return The PartitionType or std::nullopt if invalid.
[[nodiscard]] auto partition_type_from_string(std::string_view type_str) noexcept
    -> std::optional<PartitionType>;

/// Converts PartitionType to string.
[[nodiscard]] auto partition_type_to_string(PartitionType type) noexcept -> std::string_view;

/// Configuration for a single partition.
struct PartitionConfig {
    std::string name;
    std::string mountpoint;
    std::string size;
    std::string fs_name;
    PartitionType type{PartitionType::Additional};
    // instead of `InstallerConfig::mount_opts`
    std::optional<std::string> mount_opts{};

    friend auto operator==(const PartitionConfig&, const PartitionConfig&) -> bool = default;
};

/// Configuration for a single btrfs subvolume.
struct SubvolumeConfig {
    std::string subvolume;
    std::string mountpoint;
};

/// Main installer configuration.
struct InstallerConfig {
    // Install type
    std::int32_t menus{2};
    bool headless_mode{false};
    bool server_mode{false};

    // Device and filesystem
    std::optional<std::string> device{};
    std::optional<std::string> fs_name{};
    std::vector<PartitionConfig> partitions{};
    std::vector<SubvolumeConfig> subvolumes{};
    bool use_default_subvolumes{true};
    std::optional<std::string> mount_opts{};

    /// Lets the installer erase `device` and pick a layout on its own.
    /// Only consulted when `partitions` is empty. Defaults to false, so a config
    /// that forgot its layout fails instead of wiping the named disk.
    bool allow_auto_partition{false};

    /// Encrypt the swap partition on the installed system.
    bool encrypt_swap{false};

    /// Reuse the live environment's package cache for the target.
    bool hostcache{true};

    // System settings
    std::optional<std::string> hostname{};
    std::optional<std::string> locale{};
    std::optional<std::string> xkbmap{};
    std::optional<std::string> console_keymap{};
    std::optional<std::string> timezone{};

    // User settings
    std::optional<std::string> user_name{};
    std::optional<std::string> user_pass{};
    std::optional<std::string> user_shell{};
    std::optional<std::string> root_pass{};

    /// Passphrase for native ZFS encryption of the root pool.
    std::optional<std::string> zfs_passphrase{};
    /// Passphrase for LUKS2 on the root partition.
    std::optional<std::string> luks_passphrase{};

    // Packages
    std::optional<std::string> kernel{};
    std::optional<std::string> desktop{};
    std::optional<std::string> bootloader{};

    // Server Edition
    std::optional<std::string> server_profile{};
    std::vector<std::string> ssh_authorized_keys{};
    std::vector<std::string> server_extra_packages{};
    std::vector<std::uint16_t> server_extra_tcp_ports{};
    std::vector<std::uint16_t> server_extra_udp_ports{};
    std::optional<std::string> net_profiles_path{};
    // the lists of packages themselves, in place of the ones on the internet
    std::optional<std::string> net_profiles_url{};
    // pacman's configuration for the new system, in place of one generated for this processor
    std::optional<std::string> pacman_conf{};

    // Optionals
    bool autologin{false};
    std::vector<std::string> user_groups{};
    std::optional<std::string> hw_clock{};
    bool chwd{true};
    bool carry_network{true};
    bool os_prober{true};
    bool recovery{true};
    std::vector<std::string> netinstall_groups{};

    // Post-install
    std::optional<std::string> post_install{};

    /// @ref InstallContext::packages_hook. Set by a program that builds the config itself.
    std::function<std::expected<void, std::string>(const std::string&)> packages_hook{};

    /// Called while the target is still mounted, with its mountpoint. Set by a program that builds the config
    /// itself: a config file has no key for it.
    std::function<std::expected<void, std::string>(const std::string&)> post_install_hook{};
};

/// Parses installer configuration from JSON string content.
/// @param json_content The JSON configuration content.
/// @param assume_headless Treat the configuration as one for headless mode, whatever its 'headless_mode' says.
/// @return InstallerConfig on success, or error string on failure.
[[nodiscard]] auto parse_installer_config(std::string_view json_content, bool assume_headless = false) noexcept
    -> std::expected<InstallerConfig, std::string>;

/// Validates that all required fields are present for headless mode.
/// @param config The configuration to validate.
/// @return void on success, or one entry for the missing fields.
[[nodiscard]] auto validate_headless_config(const InstallerConfig& config) noexcept
    -> std::expected<void, std::vector<std::string>>;

/// Returns default InstallerConfig with sensible defaults.
[[nodiscard]] auto get_default_config() noexcept -> InstallerConfig;

/// Translate a parsed settings `InstallerConfig`.
[[nodiscard]] auto installer_config_to_inputs(const InstallerConfig& cfg) noexcept
    -> std::expected<cachyos::installer::InstallerInputs, std::string>;

}  // namespace cachyos::installer

CACHYOS_INSTALLER_EXPORT_END

#endif  // INSTALLER_CONFIG_HPP
