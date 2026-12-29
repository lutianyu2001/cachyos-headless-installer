// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/others.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/run.hpp"

#include <fnmatch.h>  // for fnmatch, FNM_CASEFOLD

#include <algorithm>   // for any_of
#include <filesystem>  // for recursive_directory_iterator, relative
#include <fstream>     // for ifstream

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_view_literals;

namespace headless {

namespace {

// the content of a file as a number that another content will not have (64-bit FNV-1a), with its length
auto checksum(const fs::path& file) noexcept -> std::string {
    std::ifstream input{file, std::ios::binary};
    std::uint64_t sum{14695981039346656037ULL};
    std::uint64_t length{};
    char buffer[65536];  // NOLINT(cppcoreguidelines-avoid-c-arrays)
    while (input.read(buffer, sizeof(buffer)) || input.gcount() > 0) {
        for (std::streamsize i = 0; i < input.gcount(); ++i) {
            sum ^= static_cast<unsigned char>(buffer[i]);
            sum *= 1099511628211ULL;
        }
        length += static_cast<std::uint64_t>(input.gcount());
    }
    return fmt::format("{:016x} {}", sum, length);
}

void show_difference(std::string_view what, const std::string& before, const std::string& after) noexcept {
    warning(fmt::format("{} changed:", what));
    const auto was = lines_of(before);
    const auto is  = lines_of(after);
    for (const auto line : was) {
        if (std::ranges::find(is, line) == is.end()) {
            fmt::print(stderr, "  - {}\n", line);
        }
    }
    for (const auto line : is) {
        if (std::ranges::find(was, line) == was.end()) {
            fmt::print(stderr, "  + {}\n", line);
        }
    }
}

}  // namespace

auto look_at_others(const Target& target) noexcept -> Others {
    Others others{};
    const auto table   = run({"sfdisk", "-d", target.disk_dev});
    const auto entries = run({"efibootmgr", "-v"});
    others.table       = table.output;
    others.entries     = entries.output;

    const WorkDirectory work{};
    if (!work.made() || !run({"mount", "-o", "ro", "-t", "vfat", target.esp_dev, work.path()}).ok()) {
        return others;
    }
    std::error_code failed{};
    for (auto entry = fs::recursive_directory_iterator{work.path(), failed}; !failed && entry != fs::recursive_directory_iterator{};
         entry.increment(failed)) {
        if (!entry->is_regular_file(failed)) {
            continue;
        }
        const auto name = "./" + fs::relative(entry->path(), work.path(), failed).string();
        // what the boot loader may write over is not the other systems'
        const bool own = std::ranges::any_of(target.own, [&](const std::string& pattern) {
            return ::fnmatch(pattern.c_str(), name.c_str(), FNM_CASEFOLD) == 0;
        });
        if (!own) {
            others.files.emplace(name, checksum(entry->path()));
        }
    }
    const bool walked = !failed;
    others.seen       = run({"umount", work.path()}).ok() && walked && table.ok() && entries.ok();
    return others;
}

auto others_changed(const Others& before, const Others& after) noexcept -> bool {
    bool changed{false};
    if (before.table != after.table) {
        show_difference("the partition table"sv, before.table, after.table);
        changed = true;
    }
    if (before.entries != after.entries) {
        show_difference("the firmware's boot entries"sv, before.entries, after.entries);
        changed = true;
    }
    // files that were there and are changed or gone; new ones are CachyOS's
    for (const auto& [name, sum] : before.files) {
        const auto now = after.files.find(name);
        if (now == after.files.end()) {
            warning(fmt::format("gone from the EFI system partition: `{}`", name));
            changed = true;
        } else if (now->second != sum) {
            warning(fmt::format("changed in the EFI system partition: `{}`", name));
            changed = true;
        }
    }
    return changed;
}

}  // namespace headless
