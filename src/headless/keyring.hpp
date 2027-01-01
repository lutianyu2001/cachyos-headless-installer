// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Where programs save passwords, when that is not what the desktop comes with.

#include <string>       // for string
#include <string_view>  // for string_view

namespace headless {

/// A desktop's choice of portals, as xdg-desktop-portal reads it, with the keyring for the one that gives a program
/// in a sandbox its secret. `portals` is the file KDE ships, empty when there is none.
[[nodiscard]] auto with_secret_portal(std::string_view portals, std::string_view keyring) noexcept -> std::string;

/// A login's PAM file with oo7's module in place of the GNOME keyring's, so that logging in opens oo7's keyring. Empty
/// when the file does not name the GNOME keyring's.
[[nodiscard]] auto with_oo7_login(std::string_view pam) noexcept -> std::string;

}  // namespace headless
