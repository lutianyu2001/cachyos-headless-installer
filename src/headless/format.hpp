// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The only formatting of the whole install: the root partition, as the settings say (the file system with the
// UUID to keep, LUKS below it, or a ZFS pool). Runs in the environment.

#include "headless/prepare.hpp"

#include <expected>  // for expected
#include <string>    // for string

namespace headless {

/// Lets go of the root partition, however far an install got: unmounts `/mnt`, exports the pool, closes the
/// encrypted device.
void release(const Settings& settings) noexcept;

/// Formats the root partition. Done again before each attempt, since the installer wants the partition empty;
/// the installer then opens what is made here.
[[nodiscard]] auto format(const Prepared& prepared) noexcept -> std::expected<void, std::string>;

}  // namespace headless
