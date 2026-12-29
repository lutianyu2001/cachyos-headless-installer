// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// What runs in the environment (`environment.hpp`): getting it ready once, then the install itself, which may be
// run again when a download fails.

#include "headless/prepare.hpp"

#include <string>  // for string

namespace headless {

/// Installs the programs the install calls, works out the packages and checks what can only be checked here.
/// `shared` is the directory both steps keep their files in. The status is 0 when all is ready.
[[nodiscard]] auto make_ready(const Prepared& prepared, const std::string& shared, bool live_medium) noexcept -> int;

/// Formats the root partition and installs CachyOS onto it. The status is 0 when the system is installed and set
/// up.
[[nodiscard]] auto install_once(const Prepared& prepared, const std::string& shared) noexcept -> int;

}  // namespace headless
