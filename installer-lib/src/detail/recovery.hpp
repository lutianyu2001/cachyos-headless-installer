#pragma once

#include "cachyos/types.hpp"

#include <expected>  // for expected
#include <string>    // for string

namespace cachyos::installer::detail {

[[nodiscard]] auto install_desktop_recovery(const InstallContext& ctx) noexcept -> std::expected<void, std::string>;

}  // namespace cachyos::installer::detail
