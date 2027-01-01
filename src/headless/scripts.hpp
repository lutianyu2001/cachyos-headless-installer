// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The scripts of the setting `scripts`: programs of the user's own that the install runs at the points it offers.
// `download` runs on this system while everything is downloaded; `packages` and `end` run in the new system, which
// has no connection to the internet then. All of them share one directory for files, in the download directory.

#include "headless/settings.hpp"

#include <expected>     // for expected
#include <string>       // for string
#include <string_view>  // for string_view

namespace headless {

/// Reads the scripts' files: most run where the files of this system are out of sight.
[[nodiscard]] auto read_scripts(Settings& settings) noexcept -> std::expected<void, std::string>;

/// Runs the scripts for `download`, each in the directory it is in. Without a connection (`online`) nothing is run,
/// and it is an error when these scripts have not all run into `downloads` before.
[[nodiscard]] auto run_download_scripts(const Settings& settings, const std::string& downloads, bool online) noexcept
    -> std::expected<void, std::string>;

/// In the environment: runs the scripts for `when` in the new system at `root`, one after another until one fails.
[[nodiscard]] auto run_scripts(const Settings& settings, std::string_view when, const std::string& shared,
    const std::string& root) noexcept -> std::expected<void, std::string>;

}  // namespace headless
