#include "detail/block_device.hpp"

#include <filesystem>  // for file_status, status

namespace fs = std::filesystem;

namespace gucc::disk::detail {

auto device_status(std::string_view device, std::error_code& ec) noexcept -> fs::file_status {
    return fs::status(device, ec);
}

}  // namespace gucc::disk::detail
