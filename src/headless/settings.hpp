// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The settings of an install, read from a TOML file: what the graphical installer lets one choose, and the
// partitions the install may touch.

#include "headless/firewall.hpp"

#include <cstddef>      // for size_t
#include <expected>     // for expected
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace headless {

/// CachyOS's recovery image, whose package puts it into the EFI system partition.
inline constexpr std::string_view kRecovery{"cachyos-recovery"};

/// A script of the user's own, and when the install runs it: `download`, `packages` or `end`.
struct Script {
    std::string when{};
    // its file, with the whole path
    std::string run{};
    // what is in the file, once `read_scripts` was called
    std::string content{};
};

/// A partition besides the root partition that is formatted too: for a directory of the new system, or as swap.
struct PartitionToFormat {
    std::string partition{};
    // the directory it is mounted at, none for swap
    std::string mount{};
    // `btrfs`, `xfs`, `ext4`, `f2fs`, `swap` or `encrypted-swap`
    std::string file_system{};
    std::string label{};
    std::string mount_options{};

    [[nodiscard]] auto is_swap() const noexcept -> bool { return file_system.ends_with("swap"); }
};

/// A subvolume of a btrfs root file system, and the directory it is mounted at.
struct Subvolume {
    std::string name{};
    std::string mount{};
};

struct Settings {
    // the partition that is formatted and installed onto, and the EFI system partition
    std::string root{};
    std::string esp{};

    std::string host_name{};
    std::string user_name{};
    std::string full_name{};
    std::string password_hash{};
    std::string root_password_hash{};
    bool user_without_password{false};
    bool autologin{false};
    std::string user_shell{"/bin/bash"};
    std::vector<std::string> user_groups{"wheel", "rfkill", "sys", "users", "lp", "video", "network", "storage", "audio"};
    std::string locale{"en_US.UTF-8"};
    std::string numbers_dates_locale{};
    std::string keymap{"us"};
    std::string keymap_variant{};
    std::string second_keymap{};
    std::string second_keymap_variant{};
    std::string keymap_switch{"alt_shift_toggle"};
    std::string keyboard_model{};
    std::string timezone{"UTC"};
    std::string hardware_clock{"utc"};
    std::vector<std::string> kernels{"linux-cachyos"};
    // what `desktop` names; the first is the one the login screen starts with
    std::vector<std::string> desktops{"kde"};
    // where programs save passwords; empty: in what the desktop comes with
    std::string keyring{};

    std::string boot_loader{"grub"};
    std::string root_file_system{"btrfs"};
    std::string root_mount_options{};
    // empty: CachyOS's own (`subvolumes_of`)
    std::vector<Subvolume> btrfs_subvolumes{};
    bool encrypt_root{false};
    std::string encryption_passphrase{};
    std::string boot_entry{"last"};
    bool list_other_systems{false};
    std::vector<PartitionToFormat> partitions_to_format{};

    // `firewall`, `firewall_incoming`, `firewall_allow` and `firewall_deny`
    Firewall firewall{};

    std::vector<std::string> additional_package_groups{};
    std::vector<std::string> additional_packages{};
    std::vector<std::string> excluded_packages{};
    // an address on the internet, or a file with its whole path
    std::string package_lists{};
    // what is in the file, once it was read
    std::string package_lists_content{};
    bool install_drivers{true};
    bool update_reminders{true};
    bool copy_network_connections{false};
    std::string ssh_authorized_keys{};
    // a list of ports for each SSH server; empty: what `ssh_ports_of` says
    std::vector<std::vector<int>> ssh_ports{};
    std::string ssh_host_keys{};
    std::string root_uuid{};
    std::string kernel_parameters{};
    std::string system_log_max_size{};
    bool save_kernel_crash_logs{false};
    std::string fstab{};
    std::vector<Script> scripts{};

    // The directory of the file that sets each of the two: files it names are looked up from there.
    std::string ssh_host_keys_directory{};
    std::string ssh_authorized_keys_directory{};
    // The files the settings were read from: the one given, then those it extends, a file's values coming before
    // those of every file after it.
    std::vector<std::string> files{};
};

/// Reads the settings file and the files its `extends` names, each from where the file that names it is. A file's
/// values replace those of the files it extends; of several files that one file extends, an earlier one's replace
/// a later one's. A key the program does not know, or a value of the wrong kind, is an error.
[[nodiscard]] auto load_settings(const std::string& file) noexcept -> std::expected<Settings, std::string>;

/// What is wrong with one setting's value, empty when nothing is. `name` is the key as the file spells it.
/// Only the settings a person may be asked for have a check of their own.
[[nodiscard]] auto check_setting(std::string_view name, std::string_view value) noexcept -> std::string;

/// The required settings that have no value: asked for on a terminal, an error without one.
[[nodiscard]] auto missing_settings(const Settings& settings) noexcept -> std::vector<std::string_view>;

/// Checks the settings against each other and against what the program can install. Needs every required
/// setting to have a value.
[[nodiscard]] auto check_settings(const Settings& settings) noexcept -> std::expected<void, std::string>;

/// What is added to the kernel's command line: `kernel_parameters`, and what other settings need there.
[[nodiscard]] auto kernel_command_line(const Settings& settings) noexcept -> std::string;

/// The subvolumes of the root file system, a directory before those in it; none where it is not btrfs. CachyOS's own
/// leave out those for what one of `partitions_to_format` holds.
[[nodiscard]] auto subvolumes_of(const Settings& settings) noexcept -> std::vector<Subvolume>;

/// Whether `path` is `directory` or something in it.
[[nodiscard]] auto is_within(std::string_view path, std::string_view directory) noexcept -> bool;

/// The ports of each SSH server of the new system, the first being `sshd.service`; none when none is started.
[[nodiscard]] auto ssh_ports_of(const Settings& settings) noexcept -> std::vector<std::vector<int>>;

/// Whether `package_lists` is an address on the internet.
[[nodiscard]] auto is_address(std::string_view lists) noexcept -> bool;

/// The shortest passphrase the root file system's encryption takes.
[[nodiscard]] auto shortest_passphrase(const Settings& settings) noexcept -> std::size_t;

/// Whether `value` has the form of a UUID as file systems carry it.
[[nodiscard]] auto is_uuid(std::string_view value) noexcept -> bool;

}  // namespace headless
