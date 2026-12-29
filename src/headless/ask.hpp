// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Asking the person at the terminal. Everything is asked before the install starts; nothing is asked after it.

#include <cstddef>      // for size_t
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view

namespace headless {

/// Whether there is a terminal to ask on.
[[nodiscard]] auto can_ask() noexcept -> bool;

/// Asks for one line. Nothing when the input ends.
[[nodiscard]] auto ask_line(std::string_view question) noexcept -> std::optional<std::string>;

/// Asks twice for something typed without echo, until the two are the same and at least `shortest` characters
/// long. Nothing when the input ends.
[[nodiscard]] auto ask_secret(std::string_view question, std::size_t shortest) noexcept -> std::optional<std::string>;

/// Asks a question that only the word `yes` answers with a yes.
[[nodiscard]] auto confirmed(std::string_view question) noexcept -> bool;

}  // namespace headless
