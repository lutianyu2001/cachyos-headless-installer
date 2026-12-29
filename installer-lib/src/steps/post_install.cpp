// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: calls `post_install_hook` after the post-install script.

#include "cachyos/steps.hpp"

// import gucc
#include "gucc/io_utils.hpp"

#include <vector>  // for vector

#include <fmt/compile.h>
#include <fmt/format.h>
#include <spdlog/spdlog.h>

namespace cachyos::installer::steps {

auto post_install(const InstallContext& ctx) noexcept -> std::expected<void, std::string> {
    if (!ctx.post_install_script.empty()) {
        spdlog::info("Running post-install script: {}", ctx.post_install_script);
        if (!gucc::utils::exec_checked(std::vector{ctx.post_install_script, ctx.mountpoint})) {
            return std::unexpected(fmt::format(FMT_COMPILE("post-install script failed: {}"), ctx.post_install_script));
        }
    }
    if (ctx.post_install_hook) {
        return ctx.post_install_hook(ctx.mountpoint);
    }
    return {};
}

}  // namespace cachyos::installer::steps
