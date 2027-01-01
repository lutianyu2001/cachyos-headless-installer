// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/file_system.hpp"
#include "headless/files.hpp"
#include "headless/run.hpp"

#include <sys/utsname.h>  // for uname

#include <charconv>    // for from_chars
#include <filesystem>  // for directory_iterator, resize_file, remove
#include <utility>     // for pair
#include <vector>      // for vector

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// lts_6.12.conf as two numbers
auto version_of(std::string_view text) noexcept -> std::pair<int, int> {
    int major{};
    int minor{};
    const auto dot = text.find('.');
    std::from_chars(text.data(), text.data() + std::min(dot, text.size()), major);
    if (dot != std::string_view::npos) {
        const auto rest = text.substr(dot + 1);
        std::from_chars(rest.data(), rest.data() + rest.size(), minor);
    }
    return {major, minor};
}

// mkfs.xfs turns on features that an older kernel does not mount, and the kernel running now is the one that
// mounts the partition for the install: the features of the newest long-term kernel that is not newer than it.
auto xfs_preset() noexcept -> std::string {
    struct utsname system{};
    if (::uname(&system) != 0) {
        return {};
    }
    const auto running = version_of(system.release);
    std::pair<int, int> best{};
    std::string preset{};
    std::error_code failed{};
    for (const auto& entry : fs::directory_iterator{"/usr/share/xfsprogs/mkfs", failed}) {
        const auto name = entry.path().filename().string();
        if (!name.starts_with("lts_"sv) || !name.ends_with(".conf"sv)) {
            continue;
        }
        const auto version = version_of(std::string_view{name}.substr(4, name.size() - 9));
        if (version <= running && version > best) {
            best   = version;
            preset = entry.path().string();
        }
    }
    return preset;
}

}  // namespace

auto make_file_system(std::string_view type, const std::string& device, const std::string& uuid, const std::string& label) noexcept -> bool {
    std::vector<std::string> command{};
    // the option that gives the label
    std::string labelled{"-L"};
    if (type == "btrfs"sv) {
        command = {"mkfs.btrfs", "-q", "-f", "-U", uuid};
    } else if (type == "ext4"sv) {
        command = {"mkfs.ext4", "-q", "-F", "-U", uuid};
    } else if (type == "xfs"sv) {
        command = {"mkfs.xfs", "-q", "-f"};
        if (const auto preset = xfs_preset(); !preset.empty()) {
            command.insert(command.end(), {"-c", fmt::format("options={}", preset)});
        }
        command.insert(command.end(), {"-m", fmt::format("uuid={}", uuid)});
    } else if (type == "f2fs"sv) {
        command  = {"mkfs.f2fs", "-q", "-f", "-U", uuid};
        labelled = "-l";
    } else if (type == "swap"sv) {
        command = {"mkswap", "-q", "-U", uuid};
    } else {
        return false;
    }
    if (!label.empty()) {
        command.insert(command.end(), {labelled, label});
    }
    command.push_back(device);
    return run(command, {.show = true}).ok();
}

auto new_uuid() noexcept -> std::string {
    return std::string{trimmed(read_file("/proc/sys/kernel/random/uuid"))};
}

auto try_options(std::string_view type, const std::string& options, const std::string& directory) noexcept -> std::expected<void, std::string> {
    const struct Place {
        std::string path;
        ~Place() {
            std::error_code failed{};
            fs::remove(path + "/image", failed);
            fs::remove(path + "/mounted", failed);
            fs::remove(path, failed);
        }
    } place{directory + "/options"};
    const auto image   = place.path + "/image";
    const auto mounted = place.path + "/mounted";
    std::error_code failed{};
    fs::create_directories(mounted, failed);
    // the smallest that XFS takes is 300 MiB; what is not written takes no room
    if (!write_file(image, {}) || (fs::resize_file(image, 400ULL << 20, failed), failed) || !make_file_system(type, image, new_uuid())) {
        return std::unexpected("could not make a file system to try them on"s);
    }
    const auto tried = run({"sh", "-c", "LC_ALL=C exec mount \"$@\" 2>&1", "mount", "-t", std::string{type}, "-o", fmt::format("loop,{}", options), image, mounted});
    if (!tried.ok()) {
        // mount: <DIRECTORY>: <WHAT IS WRONG>
        auto problem = tried.output.substr(0, tried.output.find('\n'));
        if (const auto place_named = fmt::format("mount: {}: ", mounted); problem.starts_with(place_named)) {
            problem.erase(0, place_named.size());
        }
        return std::unexpected(std::move(problem));
    }
    return run({"umount", mounted}).ok() ? std::expected<void, std::string>{} : std::unexpected("could not unmount the file system they were tried on"s);
}

}  // namespace headless
