// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: the recovery image can be left out, and its package
// writes no boot entry while it is installed.

#include "cachyos/bootloader.hpp"
#include "cachyos/packages.hpp"
#include "cachyos/steps.hpp"
#include "detail/recovery.hpp"

#include "gucc/file_utils.hpp"
#include "gucc/string_utils.hpp"

#include <filesystem>    // for remove
#include <string>        // for string
#include <string_view>   // for string_view
#include <system_error>  // for error_code

#include <fmt/compile.h>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace {

// The new system is shown no firmware variables while it is installed, and the package's script would report the boot
// entry it cannot write as a failure: this runs the same script without that step.
constexpr auto kRecoveryHook = R"hook([Trigger]
Type = Package
Operation = Install
Operation = Upgrade
Target = cachyos-recovery
Target = cachyos-recovery-legacy

[Action]
Description = Installing system recovery image...
When = PostTransaction
Exec = /usr/bin/bash -c 'exec bash -c "$(sed "s/^function create_boot_entry() {/& return 0;/" /usr/share/libalpm/scripts/cachyos-recovery-installer)" cachyos-recovery-installer install'
)hook"sv;

}  // namespace

namespace cachyos::installer::detail {

auto install_desktop_recovery(const InstallContext& ctx) noexcept -> std::expected<void, std::string> {
    if (!ctx.recovery || !steps::has_desktop(ctx)) {
        return {};
    }

    // stands in for the package's own hook, which has the same name, until the package is installed
    const auto hooks = gucc::utils::target_path(ctx.mountpoint, "/etc/pacman.d/hooks"sv);
    const auto hook  = fmt::format(FMT_COMPILE("{}/95-recovery-install.hook"), hooks);
    if (!gucc::file_utils::create_directories(hooks) || !gucc::file_utils::write_file(hook, kRecoveryHook)) {
        return std::unexpected("failed to write the hook of the recovery image"s);
    }

    auto package = ctx.is_uefi() ? "cachyos-recovery"s : "cachyos-recovery-legacy"s;
    auto installed = installer::install_packages({std::move(package)}, ctx.mountpoint, ctx.hostcache);
    std::error_code ec{};
    std::filesystem::remove(hook, ec);
    return installed;
}

}  // namespace cachyos::installer::detail

namespace cachyos::installer::steps {

auto bootloader(const InstallContext& ctx) noexcept -> std::expected<void, std::string> {
    // The package hook adds entries to the installed bootloader.
    return installer::install_bootloader(ctx).and_then([&ctx] { return detail::install_desktop_recovery(ctx); });
}

}  // namespace cachyos::installer::steps
