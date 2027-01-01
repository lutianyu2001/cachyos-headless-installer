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

}  // namespace headless
