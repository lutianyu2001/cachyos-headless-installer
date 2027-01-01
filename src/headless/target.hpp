// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// What the install will touch on this computer: the partitions, the boot loader's place in the EFI system
// partition and the firmware's boot entry. Looking at it changes nothing.

#include "headless/network.hpp"
#include "headless/settings.hpp"

#include <expected>     // for expected
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace headless {

// What the installer opens the root partition as, system-wide names both: none of them may be in use.
inline constexpr std::string_view kPool{"zpcachyos"};
inline constexpr std::string_view kMapper{"cryptroot"};

// a partition of `partitions_to_format`, in the same order
struct AlsoFormatted {
    std::string device{};
    std::string partuuid{};
    // as `size` and `holds` of the root partition
    std::string size{};
    std::string holds{};
};

struct Target {
    std::string root_dev{};
    std::string esp_dev{};
    std::string disk_dev{};
    // the root partition's size as lsblk prints it, and what it holds now, for whoever confirms
    std::string size{};
    std::string holds{};
    std::vector<AlsoFormatted> also_formatted{};
    // The UUID the new file system gets: the one the partition's file system has now, so that another system's
    // boot menu that names it goes on working. Empty with ZFS.
    std::string root_uuid{};
    std::string esp_partuuid{};
    // the boot loader's file as the firmware names it, and where the firmware looks when it has no entry
    std::string loader{};
    std::string fallback{};
    // what the boot loader may write over in the EFI system partition: its own files and CachyOS's kernels
    std::vector<std::string> own{};
    // MiB that each kernel takes in the EFI system partition, 0 where the kernels stay in the root partition
    int kernel_space{0};
    // MiB for CachyOS's recovery image, 0 where it is not installed
    int recovery_space{0};
    // the number of the firmware's entry for the boot loader, empty when there is none
    std::string entry{};
    // the entry of the GRUB of the system that is there now, where the new system brings another boot loader
    std::string stale{};
    // the SSH host keys to install, the private keys one after another
    std::string ssh_keys{};
    // the public keys that may log in as the user, a line each
    std::string authorized_keys{};
    // what `copy_network_connections` takes along
    std::vector<Connection> connections{};
};

/// Finds and checks the partitions and whatever else the install needs of this computer. Fills in
/// `settings.root_uuid` where the file leaves it empty.
[[nodiscard]] auto inspect(Settings& settings) noexcept -> std::expected<Target, std::string>;

/// The number of the firmware's boot entry that starts `loader` from the EFI system partition, empty when none.
[[nodiscard]] auto boot_entry(const Target& target, std::string_view loader) noexcept -> std::string;

/// Mounts the EFI system partition at `directory`, to be read there. It may be mounted elsewhere already, as it is on
/// most systems that are running.
[[nodiscard]] auto mount_esp(const std::string& device, const std::string& directory) noexcept -> bool;

/// Shows what the install will do.
void show_plan(const Settings& settings, const Target& target) noexcept;

/// Shows the scripts of the settings, in the order they run.
void show_scripts(const Settings& settings) noexcept;

/// Whether the partitions the settings name are on this computer.
[[nodiscard]] auto on_this_computer(const Settings& settings) noexcept -> bool;

/// What is installed, in one line.
[[nodiscard]] auto system_named(const Settings& settings) noexcept -> std::string;

/// A directory of the program's own, in memory under `/run` unless told where: removed with what is still
/// mounted in it when it goes.
class WorkDirectory final {
 public:
    explicit WorkDirectory(std::string_view below = "/run") noexcept;
    ~WorkDirectory();
    WorkDirectory(const WorkDirectory&)                    = delete;
    WorkDirectory(WorkDirectory&&)                         = delete;
    auto operator=(const WorkDirectory&) -> WorkDirectory& = delete;
    auto operator=(WorkDirectory&&) -> WorkDirectory&      = delete;

    [[nodiscard]] auto path() const noexcept -> const std::string& { return m_path; }
    [[nodiscard]] auto made() const noexcept -> bool { return !m_path.empty(); }

 private:
    std::string m_path{};
};

}  // namespace headless
