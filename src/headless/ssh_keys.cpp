// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/ssh_keys.hpp"
#include "headless/files.hpp"

#include <filesystem>  // for is_regular_file

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_view_literals;

namespace headless {

namespace {

// "[<OPTIONS>] <KIND> AAAA... [<COMMENT>]"
auto is_public_key(std::string_view line) noexcept -> bool {
    const auto words = words_of(line);
    for (std::size_t i = 0; i + 1 < words.size(); ++i) {
        if ((words[i].starts_with("ssh-"sv) || words[i].starts_with("ecdsa-"sv) || words[i].starts_with("sk-"sv)) && words[i + 1].starts_with("AAAA"sv)) {
            return true;
        }
    }
    return false;
}

}  // namespace

auto authorized_keys(std::string_view text, const std::string& directory) noexcept -> std::expected<std::string, std::string> {
    const auto wrong = [](std::string_view what) { return std::unexpected(fmt::format("`ssh_authorized_keys`: {}", what)); };
    std::string keys{};
    for (const auto line : lines_of(text)) {
        const auto named = trimmed(line);
        if (named.empty() || named.starts_with('#')) {
            continue;
        }
        if (is_public_key(named)) {
            keys += fmt::format("{}\n", named);
            continue;
        }
        const auto file = named.starts_with('/') ? std::string{named} : fmt::format("{}/{}", directory, named);
        std::error_code failed{};
        if (!fs::is_regular_file(file, failed)) {
            return wrong(fmt::format("neither a public key nor a file that is there: {}", file));
        }
        const auto before = keys.size();
        for (const auto read = read_file(file); const auto inner : lines_of(read)) {
            const auto key = trimmed(inner);
            if (key.contains("PRIVATE KEY-----"sv)) {
                return wrong(fmt::format("this is a private key, the public one is beside it with the ending \".pub\": {}", file));
            }
            if (key.empty() || key.starts_with('#')) {
                continue;
            }
            if (!is_public_key(key)) {
                return wrong(fmt::format("not every line of this file is a public key: {}", file));
            }
            keys += fmt::format("{}\n", key);
        }
        if (keys.size() == before) {
            return wrong(fmt::format("no public key in this file: {}", file));
        }
    }
    return keys;
}

}  // namespace headless
