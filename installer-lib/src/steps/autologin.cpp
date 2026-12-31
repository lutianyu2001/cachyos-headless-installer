// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: of several desktops, the first is logged in to.

#include "cachyos/steps.hpp"
#include "detail/result.hpp"

// import gucc
#include "gucc/autologin.hpp"
#include "gucc/display_manager.hpp"

#include <optional>     // for optional
#include <string_view>  // for string_view

#include <fmt/compile.h>
#include <fmt/format.h>

using namespace std::string_literals;

namespace cachyos::installer::steps {

auto autologin(const UserSettings& user, const InstallContext& ctx) noexcept -> std::expected<void, std::string> {
    if (!user.autologin) {
        return {};
    }
    if (user.username.empty()) {
        return std::unexpected("autologin requested but username is empty"s);
    }

    const auto dm = gucc::display_manager::detect_installed(ctx.mountpoint);
    if (!dm) {
        return std::unexpected("no display manager installed on target"s);
    }

    // TODO(vnepogodin): context keeps "no desktop" as empty string
    // of several desktops, the first
    const auto first   = std::string_view{ctx.desktop}.substr(0, ctx.desktop.find(' '));
    const auto desktop = first.empty() ? std::nullopt : std::optional<std::string_view>{first};
    return lift(gucc::user::enable_autologin(*dm, user.username, ctx.mountpoint, desktop),
        fmt::format(FMT_COMPILE("enable_autologin failed for dm={} user={}"), gucc::display_manager::to_string(*dm), user.username));
}

}  // namespace cachyos::installer::steps
