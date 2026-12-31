#pragma once

#include "gucc/error.hpp"
#include "gucc/io_utils.hpp"
#include "gucc/process.hpp"

#include <filesystem>    // for is_block_file
#include <string>        // for string
#include <string_view>   // for string_view
#include <system_error>  // for error_code

#include <fmt/compile.h>

namespace gucc::disk::detail {

// NOTE: here to make tests runable
[[nodiscard]] auto device_status(std::string_view device, std::error_code& ec) noexcept -> std::filesystem::file_status;

[[nodiscard]] inline auto check_block_device(std::string_view device) noexcept -> Result<void> {
    // A partition planned by a dry run may not exist yet.
    if (utils::default_runner().dry_run()) {
        return {};
    }

    std::error_code ec;
    const auto status = device_status(device, ec);
    if (ec) {
        return make_error(ErrorCode::FileIo, FMT_COMPILE("stat {}: {}"), device, ec.message());
    }

    if (!std::filesystem::is_block_file(status)) {
        return make_error(ErrorCode::InvalidArgument, FMT_COMPILE("expected a block device: {}"), device);
    }
    return {};
}

[[nodiscard]] inline auto check_device_access(std::string_view device) noexcept -> Result<void> {
    using namespace std::string_literals;
    if (auto res = check_block_device(device); !res) {
        return res;
    }
    // NOTE: without --force, wipefs requests exclusive access even with --no-act.
    return utils::exec_or_error({"/usr/bin/wipefs"s, "--no-act"s, "--all"s, "--quiet"s, "--"s, std::string{device}}, "check exclusive device access");
}

}  // namespace gucc::disk::detail
