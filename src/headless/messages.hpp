// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// What the program says to the person at the terminal, in the form of `makepkg`: `==>` for a main step, `  ->` for
// a step inside it, `==> WARNING:` and `==> ERROR:`. Colours only on a terminal, and not when `NO_COLOR` is set.

#include <string_view>  // for string_view

namespace headless {

void msg(std::string_view text) noexcept;
void msg2(std::string_view text) noexcept;
void warning(std::string_view text) noexcept;
void error(std::string_view text) noexcept;

}  // namespace headless
