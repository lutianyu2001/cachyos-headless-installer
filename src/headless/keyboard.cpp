// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/keyboard.hpp"
#include "headless/files.hpp"

#include <algorithm>   // for any_of, contains
#include <array>       // for array
#include <filesystem>  // for recursive_directory_iterator
#include <set>         // for set
#include <tuple>       // for tuple
#include <utility>     // for move

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// the layouts whose letter keys give no Latin letter (xkeyboard-config 2.49), and the variants of theirs that do
constexpr std::array kNotLatin{"af"sv, "am"sv, "ara"sv, "bd"sv, "bg"sv, "bt"sv, "by"sv, "eg"sv, "et"sv, "ge"sv, "gn"sv, "gr"sv,
    "il"sv, "in"sv, "iq"sv, "ir"sv, "kg"sv, "kh"sv, "kz"sv, "la"sv, "lk"sv, "ma"sv, "mk"sv, "mm"sv, "mn"sv, "mv"sv, "my"sv, "np"sv,
    "pk"sv, "rs"sv, "ru"sv, "sy"sv, "th"sv, "tj"sv, "tz"sv, "ua"sv, "uz"sv};
constexpr std::array kLatinVariants{"crh"sv, "cv_latin"sv, "eng"sv, "french"sv, "ku"sv, "latin"sv, "mara"sv, "rif"sv, "ruchey_en"sv, "us"sv};

auto has_latin_letters(std::string_view layout, std::string_view variant) noexcept -> bool {
    return !std::ranges::contains(kNotLatin, layout)
        || std::ranges::any_of(kLatinVariants, [&](std::string_view latin) { return variant.starts_with(latin); });
}

}  // namespace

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

auto keyboard_of(const Settings& settings) noexcept -> Keyboard {
    Keyboard keyboard{.model = settings.keyboard_model, .layouts = settings.keymap, .variants = settings.keymap_variant};
    const auto add = [&](const std::string& layouts, const std::string& variants) {
        keyboard.layouts  = layouts;
        keyboard.variants = variants == ","sv ? ""s : variants;
        keyboard.options  = fmt::format("grp:{}", settings.keymap_switch);
    };
    if (!settings.second_keymap.empty()) {
        add(fmt::format("{},{}", settings.keymap, settings.second_keymap), fmt::format("{},{}", settings.keymap_variant, settings.second_keymap_variant));
    } else if (!has_latin_letters(settings.keymap, settings.keymap_variant)) {
        add(fmt::format("us,{}", settings.keymap), fmt::format(",{}", settings.keymap_variant));
    }
    return keyboard;
}

auto check_keyboard(const Settings& settings, std::string_view list) noexcept -> std::string {
    // "! <SECTION>", then lines "<NAME> <DESCRIPTION>", a variant's description starting with "<LAYOUT>:"
    const auto has = [&](std::string_view wanted, std::string_view name, std::string_view layout = {}) {
        std::string section{};
        for (const auto line : lines_of(list)) {
            auto words = words_of(line);
            if (words.size() >= 2 && words[0] == "!"sv) {
                section = std::move(words[1]);
            } else if (section == wanted && words.size() >= 2 && words[0] == name && (layout.empty() || words[1] == fmt::format("{}:", layout))) {
                return true;
            }
        }
        return false;
    };
    for (const auto& [setting, layout, variant] : {std::tuple{"keymap"sv, std::string_view{settings.keymap}, std::string_view{settings.keymap_variant}},
             std::tuple{"second_keymap"sv, std::string_view{settings.second_keymap}, std::string_view{settings.second_keymap_variant}}}) {
        if (!layout.empty() && !has("layout"sv, layout)) {
            return fmt::format("`{}`: there is no keyboard layout \"{}\"", setting, layout);
        }
        if (!variant.empty() && !has("variant"sv, variant, layout)) {
            return fmt::format("`{}_variant`: the keyboard layout \"{}\" has no variant \"{}\"", setting, layout, variant);
        }
    }
    if (!settings.keyboard_model.empty() && !has("model"sv, settings.keyboard_model)) {
        return fmt::format("`keyboard_model`: there is no keyboard model \"{}\"", settings.keyboard_model);
    }
    if (const auto keyboard = keyboard_of(settings); !keyboard.options.empty() && !has("option"sv, keyboard.options)) {
        return fmt::format("`keymap_switch`: no keys are named \"{}\" for it", settings.keymap_switch);
    }
    return {};
}

}  // namespace headless
