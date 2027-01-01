// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Everything that happens before the install changes anything: the settings are read, what they lack is asked
// for in one go, the partitions are checked, the plan is shown and confirmed, and the formatting is confirmed
// once more. After that nothing is asked.

#include "headless/settings.hpp"
#include "headless/target.hpp"

#include <expected>  // for expected
#include <string>    // for string

namespace headless {

struct Prepared {
    Settings settings{};
    Target target{};
    // typed at the terminal: the password where the settings hold no hash (root's alone where the user has none), the
    // passphrase where they hold none
    std::string password{};
    std::string passphrase{};
    // everything is downloaded and nothing installed
    bool download_only{false};
    // for a computer other than this one: `target` says nothing then
    bool any_computer{false};
};

struct PrepareOptions {
    // only check the settings and the partitions and show the plan: nothing is asked
    bool check_only{false};
    // download and install without asking
    bool yes{false};
    bool download_only{false};
    bool any_computer{false};
};

/// The error says why the install does not start; nothing was changed then. It is empty when the user declined, which
/// was said on the terminal already.
[[nodiscard]] auto prepare(const std::string& settings_file, const PrepareOptions& options) noexcept
    -> std::expected<Prepared, std::string>;

}  // namespace headless
