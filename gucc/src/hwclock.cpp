// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: the clock's mode is recorded without setting the hardware clock.

#include "gucc/hwclock.hpp"
#include "gucc/file_utils.hpp"
#include "gucc/io_utils.hpp"
#include "gucc/string_utils.hpp"

#include <fmt/compile.h>
#include <fmt/format.h>

#include <spdlog/spdlog.h>

using namespace std::string_view_literals;

namespace {

auto set_hwclock(std::string_view mode, std::string_view root_mountpoint) noexcept -> gucc::Result<void> {
    // the clock of the running computer is not this installer's to set (a container has no clock device at all):
    // record only how the new system is to read it
    const auto upper = mode == "utc"sv ? "UTC"sv : "LOCAL"sv;
    return gucc::file_utils::write_file(gucc::utils::target_path(root_mountpoint, "/etc/adjtime"sv), fmt::format(FMT_COMPILE("0.0 0 0.0\n0\n{}\n"), upper));
}

}  // namespace

namespace gucc::hwclock {

auto set_hwclock_utc(std::string_view root_mountpoint) noexcept -> Result<void> {
    return set_hwclock("utc"sv, root_mountpoint);
}

auto set_hwclock_localtime(std::string_view root_mountpoint) noexcept -> Result<void> {
    return set_hwclock("localtime"sv, root_mountpoint);
}

}  // namespace gucc::hwclock
