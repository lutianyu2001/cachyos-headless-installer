// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/keyboard.hpp"
#include "headless/files.hpp"

#include <filesystem>  // for recursive_directory_iterator
#include <set>         // for set
#include <utility>     // for move

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

auto console_keymap(std::string_view table, std::string_view layout, std::string_view variant,
    const std::function<bool(const std::string&)>& is_keymap) noexcept -> std::string {
    // a keymap, the layout, the keyboard's model, the variant (`-` for none), options
    std::string plain{};
    std::string other{};
    for (const auto line : lines_of(table)) {
        auto words = words_of(line);
        if (words.size() < 4 || words[0].starts_with('#')) {
            continue;
        }
        // of several layouts the first counts: `ru,us`
        if (std::string_view{words[1]}.substr(0, words[1].find(',')) != layout || !is_keymap(words[0])) {
            continue;
        }
        if (!variant.empty() && words[3] == variant) {
            return std::move(words[0]);
        }
        auto& found = words[3] == "-"sv ? plain : other;
        if (found.empty()) {
            found = std::move(words[0]);
        }
    }
    if (std::string same{layout}; is_keymap(same)) {
        return same;
    }
    return !plain.empty() ? plain : !other.empty() ? other : "us"s;
}

auto console_keymap(std::string_view layout, std::string_view variant) noexcept -> std::string {
    std::set<std::string> keymaps{};
    std::error_code failed{};
    constexpr auto ending = ".map.gz"sv;
    for (auto entry = fs::recursive_directory_iterator{"/usr/share/kbd/keymaps", failed}; !failed && entry != fs::recursive_directory_iterator{}; entry.increment(failed)) {
        if (auto name = entry->path().filename().string(); name.ends_with(ending)) {
            name.resize(name.size() - ending.size());
            keymaps.insert(std::move(name));
        }
    }
    return console_keymap(read_file("/usr/share/systemd/kbd-model-map"), layout, variant, [&](const std::string& name) { return keymaps.contains(name); });
}

}  // namespace headless
