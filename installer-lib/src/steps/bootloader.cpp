#include "cachyos/bootloader.hpp"
#include "cachyos/packages.hpp"
#include "cachyos/steps.hpp"
#include "detail/recovery.hpp"

#include <string>  // for string

using namespace std::string_literals;

namespace cachyos::installer::detail {

auto install_desktop_recovery(const InstallContext& ctx) noexcept -> std::expected<void, std::string> {
    if (!steps::has_desktop(ctx)) {
        return {};
    }

    auto package = ctx.is_uefi() ? "cachyos-recovery"s : "cachyos-recovery-legacy"s;
    return installer::install_packages({std::move(package)}, ctx.mountpoint, ctx.hostcache);
}

}  // namespace cachyos::installer::detail

namespace cachyos::installer::steps {

auto bootloader(const InstallContext& ctx) noexcept -> std::expected<void, std::string> {
    // The package hook adds entries to the installed bootloader.
    return installer::install_bootloader(ctx).and_then([&ctx] { return detail::install_desktop_recovery(ctx); });
}

}  // namespace cachyos::installer::steps
