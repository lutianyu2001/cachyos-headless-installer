// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/keyring.hpp"
#include "headless/files.hpp"

#include <fmt/format.h>

using namespace std::string_view_literals;

namespace headless {

auto with_secret_portal(std::string_view portals, std::string_view keyring) noexcept -> std::string {
    constexpr auto kSecret = "org.freedesktop.impl.portal.Secret"sv;
    constexpr auto kHeader = "[preferred]"sv;

    std::string changed{};
    bool in_choices{false};
    for (const auto line : lines_of(trimmed(portals).empty() ? "[preferred]\ndefault=kde\n"sv : portals)) {
        const auto text = trimmed(line);
        if (text.starts_with('[')) {
            in_choices = text == kHeader;
        } else if (in_choices && trimmed(text.substr(0, text.find('='))) == kSecret) {
            continue;
        }
        changed += fmt::format("{}\n", line);
        if (text == kHeader) {
            changed += fmt::format("{}={}\n", kSecret, keyring);
        }
    }
    return changed;
}

auto with_oo7_login(std::string_view pam) noexcept -> std::string {
    constexpr auto kGnome = "pam_gnome_keyring.so"sv;

    std::string changed{};
    bool named{false};
    for (const auto line : lines_of(pam)) {
        const auto at = line.find(kGnome);
        if (at == std::string_view::npos || trimmed(line).starts_with('#')) {
            changed += fmt::format("{}\n", line);
            continue;
        }
        named = true;
        changed += fmt::format("{}pam_oo7.so{}\n", line.substr(0, at), line.substr(at + kGnome.size()));
    }
    return named ? changed : std::string{};
}

}  // namespace headless
