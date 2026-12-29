// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Run once the installer is done, with the new system still mounted: sets the passwords, corrects what the
// installer leaves wrong, and applies the settings the installer has no place for.

#include "headless/prepare.hpp"

#include <expected>  // for expected
#include <string>    // for string

namespace headless {

/// `root` is where the new system is mounted, `shared` the directory `make_ready` left the SSH host keys in.
[[nodiscard]] auto post_install(const Prepared& prepared, const std::string& shared, const std::string& root) noexcept
    -> std::expected<void, std::string>;

}  // namespace headless
