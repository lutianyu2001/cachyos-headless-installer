// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The keyboard of the text console, where the passphrase of an encrypted disk is typed: its keymaps have names of
// their own, `uk` for the layout `gb`.

#include <functional>   // for function
#include <string>       // for string
#include <string_view>  // for string_view

namespace headless {

/// The console's keymap for a keyboard layout and its variant. `table` is the text of systemd's kbd-model-map, and
/// `is_keymap` tells whether the console has a keymap of a name. `us` where there is none for the layout.
[[nodiscard]] auto console_keymap(std::string_view table, std::string_view layout, std::string_view variant,
    const std::function<bool(const std::string&)>& is_keymap) noexcept -> std::string;

/// The same for this system's table and keymaps.
[[nodiscard]] auto console_keymap(std::string_view layout, std::string_view variant) noexcept -> std::string;

}  // namespace headless
