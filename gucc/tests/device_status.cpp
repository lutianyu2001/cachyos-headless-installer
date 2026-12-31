#include "detail/block_device.hpp"

#include <filesystem>

namespace fs = std::filesystem;

namespace gucc::disk::detail {

auto device_status(std::string_view device, std::error_code& ec) noexcept -> fs::file_status {
    if (device == "/dev/x" || device == "/dev/sdz" || device == "/dev/sda3" || device == "/dev/vdtest" || device == "/dev/vdtest2") {
        ec.clear();
        return fs::file_status{fs::file_type::block};
    }
    return fs::status(device, ec);
}

}  // namespace gucc::disk::detail
