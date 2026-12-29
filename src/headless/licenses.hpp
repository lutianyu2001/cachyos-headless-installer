// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The licences of the program and of every library built into it, which it carries with it.

namespace headless {

/// Shows them in the pager when standard output is a terminal, and writes them out otherwise.
[[nodiscard]] auto print_licenses() noexcept -> bool;

}  // namespace headless
