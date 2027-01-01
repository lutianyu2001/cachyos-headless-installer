// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Which packages are installed: the command-line installer's own lists, with what the graphical installer
// installs and they lack, so that both installers give the same system; then what the settings add and exclude.

#include "headless/settings.hpp"

#include <expected>     // for expected
#include <functional>   // for function
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace headless {

/// The name of the graphical installer's group of packages for a desktop, empty when it has none.
[[nodiscard]] auto desktop_group(std::string_view desktop) noexcept -> std::string_view;

/// The packages of the graphical installer's groups (the text of its `netinstall.yaml`) that it would install:
/// the groups it chooses by itself, those of the desktops, and the `additional` ones. Sorted, each once.
[[nodiscard]] auto group_packages(std::string_view groups_yaml, const std::vector<std::string>& desktops,
    const std::vector<std::string>& additional) noexcept -> std::expected<std::vector<std::string>, std::string>;

/// What of the installer's lists (the text of its `net-profiles.toml`) is installed as it is: its lists for
/// every system and those of the desktops.
[[nodiscard]] auto listed_packages(std::string_view profiles, const std::vector<std::string>& desktops) noexcept -> std::string;

/// The packages one desktop has in both lists. Sorted, each once.
[[nodiscard]] auto desktop_packages(std::string_view profiles, std::string_view groups_yaml, std::string_view desktop) noexcept
    -> std::vector<std::string>;

/// The names pacman was given that no repository has, from the errors it prints in English.
[[nodiscard]] auto targets_not_found(std::string_view printed) noexcept -> std::vector<std::string>;

/// What pacman knows about a package; versions are left out.
struct PackageInfo {
    std::string name{};
    std::vector<std::string> provides{};
    std::vector<std::string> conflicts{};
    std::vector<std::string> depends{};
};

/// The packages described in what `pacman -Si` prints.
[[nodiscard]] auto package_infos(std::string_view description) noexcept -> std::vector<PackageInfo>;

/// What several desktops' packages change to be installed together.
struct Together {
    std::vector<std::string> left_out{};
    std::vector<std::string> added{};
};

/// Fits the packages of several desktops together, the first desktop's staying as they are: a later one goes
/// without its login manager, and has in place of a package that conflicts with an earlier desktop's (CachyOS's
/// settings for a desktop do) the packages that one depends on.
[[nodiscard]] auto fit_together(const std::vector<std::vector<std::string>>& desktops, const std::vector<PackageInfo>& infos) noexcept
    -> Together;

/// Adds packages to the installer's list for desktop systems.
[[nodiscard]] auto add_packages(std::string_view profiles, const std::vector<std::string>& packages) noexcept
    -> std::expected<std::string, std::string>;

/// Takes packages out of the installer's lists. The error names one that is in none of them.
[[nodiscard]] auto remove_packages(std::string_view profiles, const std::vector<std::string>& packages) noexcept
    -> std::expected<std::string, std::string>;

/// The packages that need a package, from what `pacman -Sii` prints about it. Sorted, each once.
[[nodiscard]] auto required_by(std::string_view description) noexcept -> std::vector<std::string>;

/// The `listed` packages on whose account `package` is installed, each needing it itself or through others of
/// the `installed` ones; `dependents` gives the packages that need the one it is asked about. Sorted.
[[nodiscard]] auto listed_needing(const std::string& package, const std::vector<std::string>& listed,
    const std::vector<std::string>& installed,
    const std::function<std::vector<std::string>(const std::string&)>& dependents) noexcept -> std::vector<std::string>;

/// In the environment: the names of the services the firewall comes with, which a rule of the settings cannot have,
/// read from its package in `directory`.
[[nodiscard]] auto firewall_names(const Settings& settings, const std::string& directory) noexcept
    -> std::expected<std::vector<std::string>, std::string>;

/// The names in a file of the form of /etc/services and /etc/protocols, the other names of an entry included.
[[nodiscard]] auto names_in_database(const std::string& file) noexcept -> std::vector<std::string>;

/// The files of the index (stock.hpp) that name the packages of a system: the lists of CachyOS's command line
/// installer, and the groups the graphical installer shows on its page "Additional packages".
inline constexpr std::string_view kInstallerLists{"net-profiles.toml"};
inline constexpr std::string_view kPackageGroups{"netinstall.yaml"};

/// In the environment: works out the packages for these settings from `lists` (the text of a `net-profiles.toml`) and
/// the graphical installer's groups in the directory `index`, leaves out what the repositories do not have, and writes
/// the installer's lists for this install to the file `to`.
[[nodiscard]] auto write_package_lists(const Settings& settings, const std::string& lists, const std::string& index, const std::string& to) noexcept
    -> std::expected<void, std::string>;

}  // namespace headless
