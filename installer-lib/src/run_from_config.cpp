// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: no network is waited for, and the host's own repositories are left alone.

#include "cachyos/run_from_config.hpp"
#include "cachyos/orchestrator.hpp"

// import gucc
#include "gucc/cpu.hpp"

#include <string>   // for string
#include <utility>  // for move

#include <fmt/compile.h>
#include <fmt/ranges.h>
#include <spdlog/spdlog.h>

namespace cachyos::installer {

auto run_from_config(const InstallerConfig& config, InstallSession& session) noexcept -> ValidationResult {
    const auto refuse = [](std::string error) {
        return ValidationResult{.success = false, .errors = {std::move(error)}, .warnings = {}};
    };

    // validate before touching anything
    if (auto valid = validate_headless_config(config); !valid) {
        return refuse(fmt::format(FMT_COMPILE("config validation failed: {}"), fmt::join(valid.error(), "; ")));
    }

    spdlog::info("isa_levels:={}", gucc::cpu::get_isa_levels());

    auto inputs = installer_config_to_inputs(config);
    if (!inputs) {
        return refuse(fmt::format("config conversion failed: {}", inputs.error()));
    }

    return run(inputs->ctx, inputs->sys, inputs->user, inputs->root_password, session);
}

}  // namespace cachyos::installer
