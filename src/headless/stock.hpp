// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Everything an install needs from the internet, in the download directory before the root partition is formatted:
//   image/         the layers of CachyOS's root file system, and which they are (environment.cpp)
//   packages/      the packages, under the names `kept_name` gives them
//   index/         what the packages were chosen by: the repositories' databases, the lists of the installers, the
//                  mirrors, the best first. It is `index.new/` until everything it names is there.
//   state/         how far unfinished files are, while there are any
// The install takes its packages from there, through repositories of its own on this disk, and has no network.

#include "headless/downloads.hpp"
#include "headless/settings.hpp"

#include <expected>     // for expected
#include <functional>   // for function
#include <map>          // for map
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace headless {

/// Where the download directory appears below `shared` in the environment.
inline constexpr std::string_view kDownloads{"/downloads"};
/// Where the packages appear below `shared` under their own names, as pacman's cache.
inline constexpr std::string_view kPackages{"/packages"};
/// Where the repositories on this disk are below `shared`.
inline constexpr std::string_view kRepositories{"/repositories"};
/// pacman's configuration of the new system while it is installed, below `shared`.
inline constexpr std::string_view kTargetConfiguration{"/target-pacman.conf"};

/// The servers of each repository in the text of the index's `servers.tsv`: a repository and one of its servers a line.
[[nodiscard]] auto servers_in(std::string_view text) noexcept -> std::map<std::string, std::vector<std::string>>;

/// The packages chwd asked pacman to install: `asked` has the arguments of each call on a line of its own.
[[nodiscard]] auto packages_asked_for(std::string_view asked) noexcept -> std::vector<std::string>;

/// The packages of every driver chwd knows, a list for each of its profiles, from the text of one of its files. What
/// a profile's script adds depends on the computer: the words of the script that `is_package` knows are taken, its
/// `${kernel}` standing for each of the kernels.
[[nodiscard]] auto driver_packages(std::string_view profiles, const std::vector<std::string>& kernels,
    const std::function<bool(const std::string&)>& is_package) noexcept -> std::vector<std::vector<std::string>>;

/// The names of the files in what the entries `<PACKAGE>/desc` of a repository's database say.
[[nodiscard]] auto files_in_database(std::string_view descriptions) noexcept -> std::vector<std::string>;

/// The packages the installer installs with the boot loader, after everything else.
[[nodiscard]] auto boot_loader_packages(const Settings& settings) noexcept -> std::vector<std::string>;

/// Whether the install puts CachyOS's recovery image into the EFI system partition: with a desktop, unless
/// `excluded_packages` names its package.
[[nodiscard]] auto installs_recovery(const Settings& settings) noexcept -> bool;

/// The desktops as the installer takes them, empty where it installs none.
[[nodiscard]] auto desktop_names(const Settings& settings) noexcept -> std::string;

/// In the environment, once `Stock::open` was called in it or in an earlier run of it: makes pacman use the
/// repositories on this disk, for as long as this run of the environment lasts. Nothing of the system is written to.
[[nodiscard]] auto use_repositories_on_disk(const std::string& shared) noexcept -> std::expected<void, std::string>;

/// Gives the new system at `root` the servers and pacman's configuration it is to have: until now it had those of
/// the install.
[[nodiscard]] auto give_servers(const std::string& shared, const std::string& root) noexcept -> bool;

/// The download directory, as the environment sees it. All of this runs in the environment.
class Stock final {
 public:
    /// With `online`, what is missing is downloaded; without, it is an error. With `any_computer` nothing is chosen
    /// by the hardware of this one.
    Stock(const std::string& shared, bool online, bool any_computer) noexcept;

    /// Downloads a new index, with the mirrors ranked: `index.new/`.
    [[nodiscard]] auto renew_index() noexcept -> std::expected<void, std::string>;

    /// Whether a new index is there that no finished preparation has taken yet.
    [[nodiscard]] auto renewed() const noexcept -> bool;

    /// From here on pacman takes everything from this disk.
    [[nodiscard]] auto open() noexcept -> std::expected<void, std::string>;

    /// The installer's lists of packages: CachyOS's from the index, or what `package_lists` names, which is downloaded
    /// where it is an address.
    [[nodiscard]] auto package_lists(const Settings& settings) const noexcept -> std::expected<std::string, std::string>;

    /// The directory of the index in use.
    [[nodiscard]] auto index() const noexcept -> const std::string& { return m_index; }

    /// Sees to it that the packages are there that pacman would install when it is called with these arguments, which
    /// hold `-p`. What pacman refuses is an error only with `strict`.
    [[nodiscard]] auto obtain(const std::vector<std::string>& arguments, bool strict = true) noexcept -> std::expected<void, std::string>;

    /// Goes through every installation of packages the install will make, in the same order, in an empty system of
    /// which only pacman's records are written: whatever is missing is downloaded, and packages that do not go
    /// together or have a wrong signature are found while nothing is formatted yet.
    [[nodiscard]] auto rehearse(const Settings& settings) noexcept -> std::expected<void, std::string>;

    /// The new index takes the place of the old one, and what neither it nor the image names any more goes.
    [[nodiscard]] auto finish() noexcept -> std::expected<void, std::string>;

 private:
    // removes the packages that pacman found damaged; whether there were any
    [[nodiscard]] auto remove_damaged() const noexcept -> bool;
    // puts the packages that are there into pacman's cache, under their own names
    void show_packages() const noexcept;

    // what pacman would download when it is called with these arguments
    [[nodiscard]] auto needed(const std::vector<std::string>& arguments, bool strict) const noexcept
        -> std::expected<std::vector<Download>, std::string>;
    // sees to it that they are there
    [[nodiscard]] auto bring(const std::vector<Download>& downloads) noexcept -> std::expected<void, std::string>;
    // the packages of every driver and processor, and those that `later` packages need beside each of them
    [[nodiscard]] auto obtain_for_any(const Settings& settings, const std::string& configuration, const std::string& root,
        const std::vector<const std::vector<std::string>*>& later) noexcept -> std::expected<void, std::string>;
    // writes pacman's configuration of the new system to `<SHARED>/target-pacman.conf`
    [[nodiscard]] auto configure_target() const noexcept -> std::expected<std::string, std::string>;

    std::string m_shared{};
    std::string m_directory{};
    std::string m_index{};
    bool m_online{};
    bool m_any_computer{};
    std::map<std::string, std::vector<std::string>> m_servers{};
};

}  // namespace headless
