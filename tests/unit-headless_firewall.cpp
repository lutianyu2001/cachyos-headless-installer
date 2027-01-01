// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/firewall.hpp"

#include <string>
#include <string_view>
#include <vector>

using namespace std::string_literals;
using namespace std::string_view_literals;
using headless::Firewall;
using headless::FirewallRule;

namespace {

auto ports(std::vector<std::string> which) -> FirewallRule { return FirewallRule{.ports = std::move(which)}; }

// each command on a line of its own
auto text_of(const std::vector<std::vector<std::string>>& commands) -> std::string {
    std::string text{};
    for (const auto& command : commands) {
        for (const auto& word : command) {
            text += word == command.front() ? word : " " + word;
        }
        text += '\n';
    }
    return text;
}

auto problem(std::string_view program, FirewallRule rule, bool deny = false) -> std::string {
    Firewall firewall{.program = std::string{program}};
    (deny ? firewall.deny : firewall.allow).push_back(std::move(rule));
    return headless::check_firewall(firewall);
}

}  // namespace

TEST_CASE("what a firewall can do")
{
    SECTION("the values of the settings")
    {
        CHECK(headless::check_firewall({}).empty());
        CHECK(headless::check_firewall({.program = "iptables"}).contains("`firewall`"));
        CHECK(headless::check_firewall({.incoming = "drop"}).contains("`firewall_incoming`"));
        CHECK(headless::check_firewall({.program = "none"}).empty());
        CHECK(headless::check_firewall({.program = "none", .incoming = "allow"}).contains("`none`"));
        CHECK(headless::check_firewall({.program = "none", .deny = {ports({"22/tcp"})}}).contains("`none`"));
    }
    SECTION("ports")
    {
        for (const auto* right : {"22/tcp", "1-65535/udp", "8000-8100/tcp"}) {
            CHECK(problem("ufw", ports({right})).empty());
        }
        for (const auto* bad : {"22", "tcp", "/tcp", "0/tcp", "65536/tcp", "-1/tcp", "022/tcp", "+22/tcp", "90-80/tcp", "80-80/tcp", "80:90/tcp", "80-/tcp", "80 /tcp", ""}) {
            CHECK(problem("ufw", ports({bad})).contains("not a port with its protocol"));
        }
        CHECK(problem("ufw", ports({"22/sctp"})).contains("\"tcp\" or \"udp\""));
        CHECK(problem("firewalld", ports({"22/sctp"})).empty());
        CHECK(problem("firewalld", ports({"22/icmp"})).contains("\"dccp\""));
    }
    SECTION("addresses")
    {
        for (const auto* right : {"192.168.0.7", "192.168.0.0/24", "0.0.0.0/0", "fd00::/8", "::1"}) {
            CHECK(problem("ufw", {.ports = {"22/tcp"}, .from = {right}}).empty());
        }
        for (const auto* bad : {"192.168.0", "192.168.0.0/33", "192.168.0.0/", "fd00::/129", "home", "192.168.0.0/-1", ""}) {
            CHECK(problem("ufw", {.ports = {"22/tcp"}, .from = {bad}}).contains("`from`"));
        }
        CHECK(problem("ufw", {.ports = {"22/tcp"}, .from = {"10.0.0.0/8"}, .to = {"fd00::1"}}).contains("no address of its kind"));
        CHECK(problem("ufw", {.ports = {"22/tcp"}, .from = {"10.0.0.0/8", "fd00::/8"}, .to = {"10.0.0.1"}}).contains("\"fd00::/8\""));
        CHECK(problem("ufw", {.ports = {"22/tcp"}, .from = {"10.0.0.0/8", "fd00::/8"}, .to = {"10.0.0.1", "fd00::1"}}).empty());
    }
    SECTION("protocols")
    {
        CHECK(problem("ufw", {.protocols = {"esp"}}).empty());
        CHECK(problem("ufw", {.protocols = {"icmp"}}).contains("\"vrrp\""));
        CHECK(problem("ufw", {.protocols = {"igmp"}, .from = {"fd00::/8"}}).contains("IPv4"));
        CHECK(problem("firewalld", {.protocols = {"icmp"}}).empty());
        CHECK(problem("firewalld", {.protocols = {"a\"b"}}).contains("not a protocol"));
    }
    SECTION("names and descriptions")
    {
        CHECK(problem("ufw", {.name = "dev-server_2", .description = "a & b", .ports = {"22/tcp"}}).empty());
        for (const auto* bad : {"2nd", "a b", "-a", "a/b", "名"}) {
            CHECK(problem("ufw", {.name = bad, .ports = {"22/tcp"}}).contains("`name`"));
        }
        CHECK(problem("ufw", {.description = "a", .ports = {"22/tcp"}}).contains("needs a `name`"));
        CHECK(problem("ufw", {.name = "a", .description = "a\nports=1", .ports = {"22/tcp"}}).contains("one line"));
        CHECK(headless::check_firewall({.allow = {{.name = "a", .ports = {"1/tcp"}}}, .deny = {{.name = "a", .ports = {"2/tcp"}}}}).contains("another rule"));
        CHECK(problem("ufw", {.name = "home", .from = {"10.0.0.0/8"}}).empty());
        CHECK(problem("firewalld", {.name = "home", .from = {"10.0.0.0/8"}}).contains("`name`"));
    }
    SECTION("what a rule may be about")
    {
        CHECK(problem("ufw", {}).contains("a rule needs"));
        CHECK(problem("ufw", {.from = {"10.0.0.0/8"}}).empty());
        CHECK(problem("firewalld", {.to = {"10.0.0.1"}}).empty());
    }
    SECTION("limits and answers")
    {
        CHECK(problem("ufw", {.ports = {"22/tcp"}, .limited = true}).empty());
        CHECK(problem("ufw", {.ports = {"22/tcp"}, .limited = true, .rate = "10/m"}).contains("`limit = true`"));
        CHECK(problem("firewalld", {.ports = {"22/tcp"}, .limited = true}).contains("\"10/m\""));
        for (const auto* right : {"10/m", "10000/s", "2/d"}) {
            CHECK(problem("firewalld", {.ports = {"22/tcp"}, .limited = true, .rate = right}).empty());
        }
        for (const auto* bad : {"10", "0/m", "10/w", "/m", "10/", "1/d", "10001/s", "10/ms"}) {
            CHECK(problem("firewalld", {.ports = {"22/tcp"}, .limited = true, .rate = bad}).contains("\"10/m\""));
        }
        CHECK(problem("ufw", {.ports = {"22/tcp"}, .limited = true}, true).contains("`firewall_allow`"));
        CHECK(problem("ufw", {.ports = {"22/tcp"}, .reject = true}).contains("`firewall_deny`"));
        CHECK(problem("ufw", {.ports = {"22/tcp"}, .reject = true}, true).empty());
    }
    SECTION("the same thing let in and refused")
    {
        const auto both = [](FirewallRule allow, FirewallRule deny) {
            return headless::check_firewall({.program = "firewalld", .allow = {std::move(allow)}, .deny = {std::move(deny)}});
        };
        CHECK(both(ports({"22/tcp"}), ports({"22/tcp"})).contains("both about \"22/tcp\""));
        CHECK(both(ports({"8080/tcp"}), ports({"8000-8100/tcp"})).contains("\"8080/tcp\" and \"8000-8100/tcp\""));
        CHECK(both(ports({"22/tcp"}), ports({"22/udp"})).empty());
        CHECK(both({.protocols = {"esp"}}, {.protocols = {"esp"}}).contains("\"esp\""));
        // for some addresses only: the narrower counts
        CHECK(both({.ports = {"22/tcp"}, .from = {"10.0.0.0/8"}}, ports({"22/tcp"})).empty());
        CHECK(both({.ports = {"22/tcp"}, .from = {"10.0.0.0/8"}}, {.ports = {"22/tcp"}, .from = {"10.1.2.3/8"}}).contains("from \"10.0.0.0/8\""));
        CHECK(both({.from = {"10.0.0.0/8"}}, {.from = {"10.0.0.0/8"}}).contains("everything"));
    }
    SECTION("names and protocols the new system has")
    {
        const Firewall firewalld{.program = "firewalld", .allow = {{.name = "ssh", .ports = {"22/tcp"}}, {.protocols = {"esp"}}}};
        CHECK(headless::check_firewall_names(firewalld, {"http"}, {"esp"}).empty());
        CHECK(headless::check_firewall_names(firewalld, {"http", "ssh"}, {"esp"}).contains("\"ssh\""));
        CHECK(headless::check_firewall_names(firewalld, {}, {"ah"}).contains("\"esp\""));
        // a name that ufw keeps in a comment is nobody else's
        CHECK(headless::check_firewall_names({.allow = {{.name = "ssh", .protocols = {"esp"}}}}, {"ssh"}, {"esp"}).empty());
    }
}

TEST_CASE("the ports of the SSH server are let in")
{
    using Rules = std::vector<FirewallRule>;
    const auto allowed = [](Firewall firewall) { return headless::with_ssh_ports(std::move(firewall), {{22}, {120}}).allow; };
    CHECK(allowed({}) == Rules{ports({"22/tcp", "120/tcp"})});
    CHECK(allowed({.program = "firewalld"}) == Rules{ports({"22/tcp", "120/tcp"})});
    CHECK(allowed({.incoming = "allow"}).empty());
    CHECK(allowed({.program = "none"}).empty());
    CHECK(headless::with_ssh_ports({}, {}).allow.empty());
    CHECK(headless::with_ssh_ports({}, {{22, 2222}, {120}}).allow == Rules{ports({"22/tcp", "2222/tcp", "120/tcp"})});
    // a rule of the settings decides about its port alone
    const FirewallRule own{.ports = {"100-200/tcp"}, .from = {"192.168.0.0/24"}};
    CHECK(allowed({.allow = {own}}) == Rules{own, ports({"22/tcp"})});
    CHECK(allowed({.deny = {ports({"22/tcp"})}}) == Rules{ports({"120/tcp"})});
    CHECK(allowed({.allow = {ports({"22/udp"})}}) == Rules{ports({"22/udp"}), ports({"22/tcp", "120/tcp"})});
}
TEST_CASE("what the firewalls are told")
{
    const std::vector<FirewallRule> allow{
        ports({"22/tcp"}),
        {.name = "dev-server", .description = "It's <a> & b", .ports = {"3000-3999/tcp", "8000/udp"}},
        {.name = "database", .ports = {"5432/tcp"}, .from = {"192.168.0.9/24", "fd00::/8"}, .to = {"192.168.0.5", "fd00::5"}},
        {.name = "tunnel", .description = "It's ours", .protocols = {"esp"}},
        {.from = {"192.168.0.7"}},
    };
    const std::vector<FirewallRule> deny{
        {.ports = {"5432/tcp"}, .reject = true},
        {.ports = {"9/udp"}, .from = {"192.168.0.0/16"}},
    };
    SECTION("ufw")
    {
        auto limited    = allow;
        limited.front() = {.ports = {"22/tcp"}, .limited = true};
        const Firewall firewall{.incoming = "allow", .allow = limited, .deny = deny};
        REQUIRE(headless::check_firewall(firewall).empty());
        CHECK(headless::ufw_profiles(firewall)
            == "[dev-server]\ntitle=dev-server\ndescription=It's <a> & b\nports=3000:3999/tcp|8000/udp\n"
               "\n[database]\ntitle=database\ndescription=database\nports=5432/tcp\n");
        // the last given is the first in ufw's list
        CHECK(text_of(headless::ufw_commands(firewall))
            == "ufw default allow incoming\n"
               "ufw prepend allow from any to any proto esp comment tunnel: It’s ours\n"
               "ufw prepend allow from any to any app dev-server\n"
               "ufw prepend limit from any to any port 22 proto tcp\n"
               "ufw prepend reject from any to any port 5432 proto tcp\n"
               "ufw prepend allow from fd00::/8 to fd00::5 app database\n"
               "ufw prepend deny from 192.168.0.0/16 to any port 9 proto udp\n"
               "ufw prepend allow from 192.168.0.0/24 to 192.168.0.5 app database\n"
               "ufw prepend allow from 192.168.0.7 to any\n");
    }
    SECTION("firewalld")
    {
        const Firewall firewall{.program = "firewalld", .incoming = "allow", .allow = allow, .deny = deny};
        REQUIRE(headless::check_firewall(firewall).empty());
        const auto services = headless::firewalld_services(firewall);
        REQUIRE(services.size() == 3);
        CHECK(services[0].first == "dev-server");
        CHECK(services[0].second
            == "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<service>\n  <short>dev-server</short>\n"
               "  <description>It's &lt;a&gt; &amp; b</description>\n"
               "  <port port=\"3000-3999\" protocol=\"tcp\"/>\n  <port port=\"8000\" protocol=\"udp\"/>\n</service>\n");
        CHECK(services[2].second.contains("<protocol value=\"esp\"/>"));
        CHECK(text_of(headless::firewalld_commands(firewall))
            == "firewall-offline-cmd --zone=trusted --add-service=dev-server --add-service=tunnel\n"
               "firewall-offline-cmd --zone=trusted --add-port=22/tcp\n"
               "firewall-offline-cmd --zone=trusted"
               " --add-rich-rule=rule priority=\"-5\" family=\"ipv4\" source address=\"192.168.0.7\" accept"
               " --add-rich-rule=rule priority=\"-4\" family=\"ipv4\" source address=\"192.168.0.0/24\" destination address=\"192.168.0.5\" service name=\"database\" accept"
               " --add-rich-rule=rule priority=\"-3\" family=\"ipv4\" source address=\"192.168.0.0/16\" port port=\"9\" protocol=\"udp\" drop"
               " --add-rich-rule=rule priority=\"-2\" family=\"ipv6\" source address=\"fd00::/8\" destination address=\"fd00::5\" service name=\"database\" accept"
               " --add-rich-rule=rule priority=\"-1\" port port=\"5432\" protocol=\"tcp\" reject\n"
               "firewall-offline-cmd --set-default-zone=trusted\n"
               "firewall-offline-cmd --check-config\n");
    }
    SECTION("a limit in firewalld refuses what is over it")
    {
        const Firewall firewall{.program = "firewalld", .allow = {{.ports = {"22/tcp"}, .limited = true, .rate = "10/m"}}};
        CHECK(text_of(headless::firewalld_commands(firewall))
            == "firewall-offline-cmd --zone=public"
               " --add-rich-rule=rule priority=\"-2\" port port=\"22\" protocol=\"tcp\" accept limit value=\"10/m\""
               " --add-rich-rule=rule priority=\"-1\" port port=\"22\" protocol=\"tcp\" drop\n"
               "firewall-offline-cmd --check-config\n");
    }
    SECTION("a port let in while its whole protocol is refused stays before it")
    {
        const Firewall firewall{.program = "firewalld", .allow = {ports({"22/tcp"})}, .deny = {{.protocols = {"tcp"}}}};
        CHECK(text_of(headless::firewalld_commands(firewall)).contains(
            "priority=\"-2\" port port=\"22\" protocol=\"tcp\" accept --add-rich-rule=rule priority=\"-1\" protocol value=\"tcp\" drop"));
    }
    SECTION("the packages")
    {
        CHECK(headless::firewall_packages({}, true) == std::vector{"ufw"s, "ufw-extras"s});
        CHECK(headless::firewall_packages({.program = "firewalld"}, true) == std::vector{"firewalld"s, "firewall-config"s});
        CHECK(headless::firewall_packages({.program = "firewalld"}, false) == std::vector{"firewalld"s});
        CHECK(headless::firewall_packages({.program = "none"}, true).empty());
    }
    SECTION("the plan")
    {
        CHECK(headless::describe(allow[0]) == "22/tcp");
        CHECK(headless::describe(allow[2]) == "database (5432/tcp) from 192.168.0.9/24, fd00::/8 to 192.168.0.5, fd00::5");
        CHECK(headless::describe(allow[4]) == "everything from 192.168.0.7");
        CHECK(headless::describe(deny[0]) == "5432/tcp, with an answer");
        CHECK(headless::describe({.ports = {"22/tcp"}, .limited = true, .rate = "10/m"}) == "22/tcp, at most 10/m");
    }
}
