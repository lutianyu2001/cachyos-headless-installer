// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// What the install must leave as it is: the partition table, the firmware's boot entries, and the files in the
// EFI system partition that are not CachyOS's. Looked at before and after, from outside the environment.

#include "headless/target.hpp"

#include <map>     // for map
#include <string>  // for string

namespace headless {

struct Others {
    std::string table{};
    std::string entries{};
    // the other systems' files in the EFI system partition, each with a checksum of its content
    std::map<std::string, std::string> files{};
    bool seen{false};
};

/// Reads the three. `seen` is false when one of them could not be read.
[[nodiscard]] auto look_at_others(const Target& target) noexcept -> Others;

/// Says what differs, and whether anything does. Files that are new are CachyOS's and do not count.
[[nodiscard]] auto others_changed(const Others& before, const Others& after) noexcept -> bool;

}  // namespace headless
