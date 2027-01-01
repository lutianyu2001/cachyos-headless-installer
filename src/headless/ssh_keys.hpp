// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The public keys that may log in to the new system over SSH.

#include <expected>     // for expected
#include <string>       // for string
#include <string_view>  // for string_view

namespace headless {

/// The lines of the user's `authorized_keys`, a key each: `text` holds the keys themselves and, on other lines, files
/// that hold keys, named from `directory`. The error says what is no public key.
[[nodiscard]] auto authorized_keys(std::string_view text, const std::string& directory) noexcept -> std::expected<std::string, std::string>;

}  // namespace headless
