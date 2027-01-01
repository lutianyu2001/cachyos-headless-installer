// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/network.hpp"

#include <string_view>

using namespace std::string_view_literals;

TEST_CASE("a saved connection is taken over")
{
    SECTION("as it is")
    {
        constexpr auto text = "[connection]\nid=Office\ntype=wifi\n\n[wifi-security]\nkey-mgmt=wpa-psk\npsk=made up\n"sv;
        const auto taken = headless::connection_in("Office.nmconnection", text, "sky");
        REQUIRE(taken.has_value());
        CHECK(taken->name == "Office");
        CHECK(taken->file == "Office.nmconnection");
        CHECK(taken->content == text);
    }
    SECTION("for the new system's user where it was for one user alone")
    {
        const auto taken = headless::connection_in("Home.nmconnection", "[connection]\nid=Home\ntype=wifi\npermissions=user:someone:;\n", "sky");
        REQUIRE(taken.has_value());
        CHECK(taken->content == "[connection]\nid=Home\ntype=wifi\npermissions=user:sky:;\n");
    }
    SECTION("not what NetworkManager made up by itself, nor what is no connection")
    {
        CHECK_FALSE(headless::connection_in("a", "[connection]\nid=docker0\ntype=bridge\n[.nmmeta]\nnm-generated=true\n", "sky").has_value());
        CHECK_FALSE(headless::connection_in("a", "[connection]\nid=x\ntype=tun\n[.nmmeta]\nvolatile=true\n", "sky").has_value());
        CHECK_FALSE(headless::connection_in("a", "[connection]\nid=lo\ntype=loopback\n", "sky").has_value());
        CHECK_FALSE(headless::connection_in("a", "", "sky").has_value());
    }
}
