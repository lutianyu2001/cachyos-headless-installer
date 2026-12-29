// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The firmware's boot entry for the new system: added and put into the boot order as the settings say, from
// outside the environment, once the install is done.

#include "headless/prepare.hpp"

#include <expected>  // for expected
#include <string>    // for string

namespace headless {

/// Gives the number of CachyOS's entry, empty when there is none and none was asked for.
[[nodiscard]] auto set_boot_entry(const Prepared& prepared) noexcept -> std::expected<std::string, std::string>;

/// The entry the firmware starts first, empty when it cannot be read.
[[nodiscard]] auto first_boot_entry() noexcept -> std::string;

}  // namespace headless
