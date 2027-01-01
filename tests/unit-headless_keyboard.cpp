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
