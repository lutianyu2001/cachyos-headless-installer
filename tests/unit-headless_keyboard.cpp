// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/keyboard.hpp"

#include <set>
#include <string>
#include <string_view>

using namespace std::string_view_literals;

TEST_CASE("the console's keymap for a layout")
{
    // lines of systemd's own table
    constexpr auto table = R"(# Generated from system-config-keyboard's model list
# consolelayout		xlayout	xmodel		xvariant	xoptions
sg			ch	pc105		de_nodeadkeys	terminate:ctrl_alt_bksp
uk			gb	pc105		-		terminate:ctrl_alt_bksp
de			de	pc105		-		terminate:ctrl_alt_bksp
de-latin1-nodeadkeys	de	pc105		nodeadkeys	terminate:ctrl_alt_bksp
bg_bds-utf8		bg,us	pc105		-		terminate:ctrl_alt_bksp,grp:shifts_toggle
missing			xx	pc105		-		-
)"sv;
    const std::set<std::string> keymaps{"sg", "uk", "de", "de-latin1-nodeadkeys", "bg_bds-utf8", "us", "fr"};
    const auto keymap = [&](std::string_view layout, std::string_view variant) {
        return headless::console_keymap(table, layout, variant, [&](const std::string& name) { return keymaps.contains(name); });
    };

    CHECK(keymap("us", "") == "us");
    CHECK(keymap("gb", "") == "uk");
    CHECK(keymap("de", "") == "de");
    CHECK(keymap("de", "nodeadkeys") == "de-latin1-nodeadkeys");
    // a variant the console does not know: the layout without it
    CHECK(keymap("de", "neo") == "de");
    CHECK(keymap("gb", "dvorak") == "uk");
    CHECK(keymap("bg", "") == "bg_bds-utf8");
    // only with a variant, not in the table, not there, and none at all
    CHECK(keymap("ch", "") == "sg");
    CHECK(keymap("fr", "") == "fr");
    CHECK(keymap("xx", "") == "us");
    CHECK(keymap("cn", "") == "us");
}

TEST_CASE("the keyboard of the settings")
{
    headless::Settings settings{};
    const auto keyboard = [&] {
        const auto made = headless::keyboard_of(settings);
        return made.model + "|" + made.layouts + "|" + made.variants + "|" + made.options;
    };
    settings.keymap = "de";
    CHECK(keyboard() == "|de||");
    settings.keymap_variant = "nodeadkeys";
    settings.keyboard_model = "pc105";
    CHECK(keyboard() == "pc105|de|nodeadkeys|");

    // a layout without Latin letters gets one that has them, unless the settings name two
    settings = {};
    settings.keymap = "ru";
    CHECK(keyboard() == "|us,ru||grp:alt_shift_toggle");
    settings.keymap_variant = "phonetic";
    CHECK(keyboard() == "|us,ru|,phonetic|grp:alt_shift_toggle");
    settings.keymap = "rs";
    settings.keymap_variant = "latin";
    CHECK(keyboard() == "|rs|latin|");

    settings = {};
    settings.keymap        = "ru";
    settings.second_keymap = "us";
    settings.keymap_switch = "caps_toggle";
    CHECK(keyboard() == "|ru,us||grp:caps_toggle");
    settings.second_keymap_variant = "dvorak";
    CHECK(keyboard() == "|ru,us|,dvorak|grp:caps_toggle");
}

TEST_CASE("the keyboard is looked up in X11's list")
{
    constexpr auto list = R"(! model
  pc105           Generic 105-key PC
! layout
  us              English (US)
  de              German
! variant
  dvorak          us: English (Dvorak)
  neo             de: German (Neo 2)
! option
  grp                  Switching to another layout
  grp:caps_toggle      Caps Lock
)"sv;
    headless::Settings settings{};
    const auto problem = [&] { return headless::check_keyboard(settings, list); };
    settings.keymap = "us";
    CHECK(problem().empty());
    settings.keymap_variant = "dvorak";
    settings.keyboard_model = "pc105";
    CHECK(problem().empty());
    settings.keymap_variant = "neo";
    CHECK(problem() == "`keymap_variant`: the keyboard layout \"us\" has no variant \"neo\"");
    settings.keymap_variant.clear();
    settings.second_keymap = "de";
    CHECK(problem() == "`keymap_switch`: no keys are named \"alt_shift_toggle\" for it");
    settings.keymap_switch = "caps_toggle";
    settings.second_keymap_variant = "neo";
    CHECK(problem().empty());
    settings.second_keymap = "xx";
    CHECK(problem() == "`second_keymap`: there is no keyboard layout \"xx\"");
    settings.second_keymap.clear();
    settings.second_keymap_variant.clear();
    settings.keyboard_model = "pc999";
    CHECK(problem() == "`keyboard_model`: there is no keyboard model \"pc999\"");
}
