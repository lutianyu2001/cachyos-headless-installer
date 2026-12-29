// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: expects every ufw command in a network namespace of its own; tests
// `allow_kdeconnect_in_firewalld()`.

#include "doctest_compatibility.h"

#include "gucc/firewall.hpp"
#include "gucc/logger.hpp"
#include "gucc/testing/command_stub.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include <spdlog/sinks/callback_sink.h>
#include <spdlog/spdlog.h>

namespace {
auto has(const std::vector<std::string>& rules, std::string_view needle) -> bool {
    return std::ranges::contains(rules, std::string{needle});
}

// every ufw command runs in a network namespace of its own, and the one that enables ufw is the last
void check_isolated(const std::vector<std::string>& lines) {
    std::vector<std::string> ufw_lines;
    std::ranges::copy_if(lines, std::back_inserter(ufw_lines), [](std::string_view line) { return line.contains("ufw ") && !line.contains("systemctl"); });
    REQUIRE(!ufw_lines.empty());
    CHECK(std::ranges::all_of(ufw_lines, [](std::string_view line) { return line.starts_with("unshare --net -- ufw "); }));
    CHECK(ufw_lines.back() == "unshare --net -- ufw --force enable");
    CHECK(std::ranges::count_if(ufw_lines, [](std::string_view line) { return line.ends_with(" enable"); }) == 1);
}
}  // namespace

TEST_CASE("ufw")
{
    auto callback_sink = std::make_shared<spdlog::sinks::callback_sink_mt>([](const spdlog::details::log_msg&) {});
    auto logger        = std::make_shared<spdlog::logger>("default", callback_sink);
    spdlog::set_default_logger(logger);
    gucc::logger::set_logger(logger);

    SECTION("ssh")
    {
        const auto rules = gucc::firewall::make_ufw_rules({22, 80, 443}, {});
        CHECK(has(rules, "default deny incoming"));
        CHECK(has(rules, "default allow outgoing"));
        CHECK(has(rules, "limit 22/tcp"));
        CHECK(!has(rules, "allow 22/tcp"));
        CHECK(has(rules, "allow 80/tcp"));
        CHECK(has(rules, "allow 443/tcp"));
    }
    SECTION("minimal")
    {
        const auto rules = gucc::firewall::make_ufw_rules({22}, {});
        CHECK(has(rules, "default deny incoming"));
        CHECK(has(rules, "limit 22/tcp"));
        CHECK(!has(rules, "allow 80/tcp"));
        CHECK(!has(rules, "allow 443/tcp"));
    }
    SECTION("extra udp")
    {
        const auto rules = gucc::firewall::make_ufw_rules({22}, {51820});
        CHECK(has(rules, "allow 51820/udp"));
    }
    SECTION("defaults order")
    {
        const auto rules = gucc::firewall::make_ufw_rules({22, 9090}, {});
        REQUIRE(rules.size() >= 2);
        CHECK(rules[0] == "default deny incoming");
        CHECK(rules[1] == "default allow outgoing");
    }
    SECTION("desktop leaves the host's firewall alone")
    {
        gucc::utils::testing::ScopedCommandStub stub;
        stub.on_prefix("", {});
        REQUIRE(gucc::firewall::enable_ufw("/mnt", true).has_value());
        check_isolated(stub.command_lines());
        CHECK(has(stub.command_lines(), R"(unshare --net -- ufw allow "KDE Connect")"));
    }
    SECTION("server leaves the host's firewall alone")
    {
        gucc::utils::testing::ScopedCommandStub stub;
        stub.on_prefix("", {});
        REQUIRE(gucc::firewall::configure_server_firewall("/mnt", {22, 443}, {51820}).has_value());
        check_isolated(stub.command_lines());
        CHECK(has(stub.command_lines(), "unshare --net -- ufw limit 22/tcp"));
    }
    SECTION("firewalld gets KDE Connect's rule written, with nothing loaded")
    {
        gucc::utils::testing::ScopedCommandStub stub;
        stub.on_prefix("", {});
        REQUIRE(gucc::firewall::allow_kdeconnect_in_firewalld("/mnt").has_value());
        CHECK(has(stub.command_lines(), "firewall-offline-cmd --add-service=kdeconnect"));
        CHECK(std::ranges::none_of(stub.command_lines(), [](std::string_view line) { return line.contains("firewall-cmd"); }));
    }
}
