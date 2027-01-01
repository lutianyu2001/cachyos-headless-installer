// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The keyboard of the text consoles and of the graphical sessions.

#include "headless/settings.hpp"

#include <functional>   // for function
#include <string>       // for string
#include <string_view>  // for string_view

namespace headless {

/// The console's keymap for a keyboard layout as X11 names it, from `table` (systemd's kbd-model-map). Where the
/// table has no line for the variant, the layout without it counts; where it has none for the layout, a keymap of
/// the layout's own name, then `us`. `is_keymap` says whether a keymap is there.
[[nodiscard]] auto console_keymap(std::string_view table, std::string_view layout, std::string_view variant,
    const std::function<bool(const std::string&)>& is_keymap) noexcept -> std::string;

/// The same, from the files of this system.
[[nodiscard]] auto console_keymap(std::string_view layout, std::string_view variant) noexcept -> std::string;

/// The keyboard as X11's settings name it; what is empty is not set.
struct Keyboard {
    std::string model{};
    // joined by commas, the first being the one a session starts with
    std::string layouts{};
    std::string variants{};
    std::string options{};
};

/// The keyboard of the settings. A layout without Latin letters that is the only one gets `us` before it, as the
/// graphical installer gives it: a password could not be typed otherwise.
[[nodiscard]] auto keyboard_of(const Settings& settings) noexcept -> Keyboard;

/// What is wrong with the keyboard of the settings by `list` (X11's base.lst), empty when nothing is.
[[nodiscard]] auto check_keyboard(const Settings& settings, std::string_view list) noexcept -> std::string;

}  // namespace headless
