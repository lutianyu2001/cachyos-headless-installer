// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Which packages are installed: the command-line installer's own lists, with what the graphical installer
// installs and they lack, so that both installers give the same system; then what the settings add and exclude.

#include "headless/settings.hpp"

#include <expected>     // for expected
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace headless {

/// The name of the graphical installer's group of packages for a desktop, empty when it has none.
[[nodiscard]] auto desktop_group(std::string_view desktop) noexcept -> std::string_view;

/// The packages of the graphical installer's groups (the text of its `netinstall.yaml`) that it would install:
/// the groups it chooses by itself, the one of the desktop, and the `additional` ones. Sorted, each once.
[[nodiscard]] auto group_packages(std::string_view groups_yaml, std::string_view desktop_group,
    const std::vector<std::string>& additional) noexcept -> std::expected<std::vector<std::string>, std::string>;

/// What of the installer's lists (the text of its `net-profiles.toml`) is installed as it is: its lists for
/// every system and the one of the desktop.
[[nodiscard]] auto listed_packages(std::string_view profiles, std::string_view desktop) noexcept -> std::string;

/// Adds packages to the installer's list for desktop systems.
[[nodiscard]] auto add_packages(std::string_view profiles, const std::vector<std::string>& packages) noexcept
    -> std::expected<std::string, std::string>;

/// Takes packages out of the installer's lists. The error names one that is in none of them.
[[nodiscard]] auto remove_packages(std::string_view profiles, const std::vector<std::string>& packages) noexcept
    -> std::expected<std::string, std::string>;

/// In the environment: downloads both lists, works out the packages for these settings and writes the
/// installer's lists for this install to the file `to`.
[[nodiscard]] auto write_package_lists(const Settings& settings, const std::string& to) noexcept -> std::expected<void, std::string>;

}  // namespace headless
