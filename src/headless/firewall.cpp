// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/firewall.hpp"

#include <arpa/inet.h>  // for inet_pton, inet_ntop

#include <algorithm>  // for find, any_of, all_of, stable_sort, replace
#include <array>      // for array
#include <charconv>   // for from_chars
#include <optional>   // for optional
#include <ranges>     // for views::reverse, views::join
#include <tuple>      // for tuple

#include <fmt/format.h>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// ufw knows no others; of these it has the last two for IPv4 alone
constexpr std::array kUfwProtocols{"ah"sv, "esp"sv, "gre"sv, "vrrp"sv, "igmp"sv, "ipv6"sv};
// the longest value ufw reads in a profile, in bytes
constexpr std::size_t kLongestValue{1024};
constexpr std::size_t kLongestName{64};

auto number(std::string_view text, int highest) noexcept -> std::optional<int> {
    int value{};
    const auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), value);
    // a digit first: neither a sign nor a leading zero
    if (problem != std::errc{} || end != text.data() + text.size() || value < 0 || value > highest || text.front() == '-'
        || (text.front() == '0' && text.size() > 1)) {
        return std::nullopt;
    }
    return value;
}

struct Port {
    int first{};
    int last{};
    std::string_view protocol{};
};

auto port_of(std::string_view text) noexcept -> std::optional<Port> {
    const auto slash = text.find('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    const auto range = text.substr(0, slash);
    const auto dash  = range.find('-');
    const auto first = number(range.substr(0, dash), 65535);
    const auto last  = dash == std::string_view::npos ? first : number(range.substr(dash + 1), 65535);
    if (!first || !last || *first == 0 || *last < *first || (dash != std::string_view::npos && *first == *last)) {
        return std::nullopt;
    }
    return Port{.first = *first, .last = *last, .protocol = text.substr(slash + 1)};
}

// `first<BETWEEN>last`, or the one port
auto range_text(const Port& port, char between) -> std::string {
    return port.first == port.last ? fmt::format("{}", port.first) : fmt::format("{}{}{}", port.first, between, port.last);
}

struct Address {
    // as the firewalls write it: a network without the bits of a computer in it
    std::string text{};
    bool v6{false};
    // how many bits it leaves open: the fewer, the narrower
    int open_bits{};
};

// an IPv4 or IPv6 address, or a network such as 192.168.0.0/24
auto address_of(const std::string& text) noexcept -> std::optional<Address> {
    const auto slash = text.find('/');
    const auto host  = text.substr(0, slash);
    const bool v6    = host.contains(':');
    const int bits   = v6 ? 128 : 32;
    const int family = v6 ? AF_INET6 : AF_INET;
    std::array<unsigned char, 16> bytes{};
    const auto prefix = slash == std::string::npos ? bits : number(std::string_view{text}.substr(slash + 1), bits);
    if (!prefix || ::inet_pton(family, host.c_str(), bytes.data()) != 1) {
        return std::nullopt;
    }
    for (int bit = *prefix; bit < bits; ++bit) {
        bytes[static_cast<std::size_t>(bit / 8)] &= static_cast<unsigned char>(~(0x80U >> static_cast<unsigned>(bit % 8)));
    }
    std::array<char, INET6_ADDRSTRLEN> written{};
    if (::inet_ntop(family, bytes.data(), written.data(), written.size()) == nullptr) {
        return std::nullopt;
    }
    std::string plain{written.data()};
    if (*prefix != bits) {
        plain += fmt::format("/{}", *prefix);
    }
    return Address{.text = std::move(plain), .v6 = v6, .open_bits = bits - *prefix};
}

// A rule's source and destination, one of each.
struct Way {
    std::optional<Address> from{};
    std::optional<Address> to{};

    [[nodiscard]] auto same(const Way& other) const -> bool {
        const auto text = [](const std::optional<Address>& address) { return address ? address->text : std::string{}; };
        return text(from) == text(other.from) && text(to) == text(other.to);
    }
    // any address is wider than every network
    [[nodiscard]] auto width() const -> std::pair<int, int> {
        return {from ? from->open_bits : 1000, to ? to->open_bits : 1000};
    }
    // `ipv4`, `ipv6`, or neither when it is for both
    [[nodiscard]] auto family() const -> std::string_view {
        const auto& either = from ? from : to;
        return !either ? ""sv : either->v6 ? "ipv6"sv : "ipv4"sv;
    }
};

auto addresses_of(const std::vector<std::string>& texts) -> std::vector<std::optional<Address>> {
    if (texts.empty()) {
        return {std::nullopt};
    }
    std::vector<std::optional<Address>> addresses{};
    for (const auto& text : texts) {
        addresses.push_back(address_of(text));
    }
    return addresses;
}

// each source with each destination of the same kind of address
auto ways_of(const FirewallRule& rule) -> std::vector<Way> {
    std::vector<Way> ways{};
    for (const auto& from : addresses_of(rule.from)) {
        for (const auto& to : addresses_of(rule.to)) {
            if (!from || !to || from->v6 == to->v6) {
                ways.push_back(Way{.from = from, .to = to});
            }
        }
    }
    return ways;
}

// What a single rule of a firewall is about; the more it covers, the later it comes among those for one way.
enum class Matter { Ports, Protocol, Everything };

// what the settings' rules come down to: one for each way and each matter a firewall takes in one rule
struct Single {
    const FirewallRule* rule{};
    bool deny{};
    Way way{};
    Matter matter{};
    // the port or the protocol; empty for all the ports of a named rule, or everything
    std::string_view what{};
};

// `whole`: the firewall takes a named rule's protocols together with its ports, under its name
auto singles_of(const Firewall& firewall, bool whole) -> std::vector<Single> {
    std::vector<Single> singles{};
    const auto add = [&](const FirewallRule& rule, bool deny) {
        for (const auto& way : ways_of(rule)) {
            const auto one = [&](Matter matter, std::string_view what) {
                singles.push_back(Single{.rule = &rule, .deny = deny, .way = way, .matter = matter, .what = what});
            };
            const bool named = !rule.name.empty();
            if (rule.ports.empty() && rule.protocols.empty()) {
                one(Matter::Everything, {});
                continue;
            }
            if (named && whole) {
                one(rule.ports.empty() ? Matter::Protocol : Matter::Ports, {});
                continue;
            }
            if (named && !rule.ports.empty()) {
                one(Matter::Ports, {});
            } else {
                for (const auto& port : rule.ports) {
                    one(Matter::Ports, port);
                }
            }
            for (const auto& protocol : rule.protocols) {
                one(Matter::Protocol, protocol);
            }
        }
    };
    for (const auto& rule : firewall.deny) {
        add(rule, true);
    }
    for (const auto& rule : firewall.allow) {
        add(rule, false);
    }
    std::ranges::stable_sort(singles, {}, [](const Single& single) {
        const int action = single.deny ? 0 : single.rule->limited ? 1 : 2;
        return std::tuple{single.way.width(), single.matter, action};
    });
    return singles;
}

// the first thing both rules are about, empty when there is none
auto shared_matter(const FirewallRule& one, const FirewallRule& other) -> std::string {
    if (one.ports.empty() && one.protocols.empty() && other.ports.empty() && other.protocols.empty()) {
        return "everything";
    }
    for (const auto& text : one.ports) {
        for (const auto& against : other.ports) {
            const auto port  = port_of(text);
            const auto port2 = port_of(against);
            if (port->protocol == port2->protocol && port->first <= port2->last && port2->first <= port->last) {
                return text == against ? fmt::format("\"{}\"", text) : fmt::format("\"{}\" and \"{}\"", text, against);
            }
        }
    }
    for (const auto& protocol : one.protocols) {
        if (std::ranges::find(other.protocols, protocol) != other.protocols.end()) {
            return fmt::format("\"{}\"", protocol);
        }
    }
    return {};
}

constexpr auto letter(char ch) -> bool { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); }
constexpr auto digit(char ch) -> bool { return ch >= '0' && ch <= '9'; }

auto listed(const auto& values) -> std::string {
    std::string text{};
    for (std::size_t i = 0; i < values.size(); ++i) {
        text += i == 0 ? "" : i + 1 == values.size() ? " or " : ", ";
        text += fmt::format("\"{}\"", values[i]);
    }
    return text;
}

// what is wrong with one rule by itself
auto problem_of(const FirewallRule& rule, bool deny, bool ufw) -> std::string {
    if (!rule.name.empty()) {
        const bool known_form = letter(rule.name.front()) && rule.name.size() <= kLongestName
            && std::ranges::all_of(rule.name, [](char ch) { return letter(ch) || digit(ch) || ch == '-' || ch == '_'; });
        if (!known_form) {
            return fmt::format("`name`: letters, digits, \"-\" and \"_\", a letter first, at most {} of them, not \"{}\"", kLongestName, rule.name);
        }
    }
    if (!rule.description.empty()) {
        if (rule.name.empty()) {
            return "`description` needs a `name`";
        }
        if (std::ranges::any_of(rule.description, [](char ch) { return static_cast<unsigned char>(ch) < 0x20; }) || rule.description.size() > kLongestValue) {
            return fmt::format("`description`: one line of at most {} bytes", kLongestValue);
        }
    }
    const auto carried = ufw ? std::vector{"tcp"sv, "udp"sv} : std::vector{"tcp"sv, "udp"sv, "sctp"sv, "dccp"sv};
    for (const auto& text : rule.ports) {
        const auto port = port_of(text);
        if (!port) {
            return fmt::format("not a port with its protocol, such as \"22/tcp\" or \"8000-8100/udp\": \"{}\"", text);
        }
        if (std::ranges::find(carried, port->protocol) == carried.end()) {
            return fmt::format("\"{}\": the protocol of a port is {} with `firewall = \"{}\"`", text, listed(carried), ufw ? "ufw" : "firewalld");
        }
    }
    for (const auto* addresses : {&rule.from, &rule.to}) {
        for (const auto& text : *addresses) {
            if (!address_of(text)) {
                return fmt::format("`{}`: not an address or a network such as \"192.168.0.0/24\": \"{}\"", addresses == &rule.from ? "from" : "to", text);
            }
        }
    }
    for (const auto& protocol : rule.protocols) {
        if (!ufw) {
            // whether there is such a protocol is asked on the new system
            if (protocol.empty() || !std::ranges::all_of(protocol, [](char ch) { return ch > ' ' && ch != '"' && ch < 0x7f; })) {
                return fmt::format("`protocols`: not a protocol: \"{}\"", protocol);
            }
            continue;
        }
        if (std::ranges::find(kUfwProtocols, protocol) == kUfwProtocols.end()) {
            return fmt::format("`protocols`: with `firewall = \"ufw\"` {}, not \"{}\"", listed(kUfwProtocols), protocol);
        }
        if ((protocol == "igmp"sv || protocol == "ipv6"sv) && std::ranges::any_of(ways_of(rule), [](const Way& way) { return way.family() == "ipv6"sv; })) {
            return fmt::format("`protocols`: ufw has \"{}\" for IPv4 addresses alone", protocol);
        }
    }
    const bool everything = rule.ports.empty() && rule.protocols.empty();
    if (everything && rule.from.empty() && rule.to.empty()) {
        return "a rule needs `ports`, `protocols`, `from` or `to`";
    }
    if (everything && !ufw && !rule.name.empty()) {
        return "`name`: firewalld names only a rule that has `ports` or `protocols`";
    }
    // every address has to be in one of the pairs
    const auto ways = ways_of(rule);
    for (const auto* addresses : {&rule.from, &rule.to}) {
        for (const auto& text : *addresses) {
            const auto address = address_of(text)->text;
            const bool used    = std::ranges::any_of(ways, [&](const Way& way) {
                const auto& end = addresses == &rule.from ? way.from : way.to;
                return end && end->text == address;
            });
            if (!used) {
                return fmt::format("\"{}\" has no address of its kind (IPv4 or IPv6) in `{}`", text, addresses == &rule.from ? "to" : "from");
            }
        }
    }
    if (rule.limited && deny) {
        return "`limit` is for `firewall_allow`";
    }
    if (rule.reject && !deny) {
        return "`reject` is for `firewall_deny`";
    }
    if (rule.limited && ufw && !rule.rate.empty()) {
        return "`limit`: ufw has one limit of its own, 5 connections in 30 seconds from one address: `limit = true`";
    }
    if (rule.limited && !ufw) {
        const auto slash = rule.rate.find('/');
        const auto unit  = slash == std::string::npos ? std::string{} : rule.rate.substr(slash + 1);
        const auto count = slash == std::string::npos || slash == 0 ? std::nullopt : number(std::string_view{rule.rate}.substr(0, slash), 10000);
        // firewalld takes no rate as slow as one a day
        if (!count || *count == 0 || unit.size() != 1 || !"smhd"sv.contains(unit) || (*count == 1 && unit == "d")) {
            return "`limit`: with firewalld a number of connections for a second, a minute, an hour or a day, such as \"10/m\" (`s`, `m`, `h` or `d`)";
        }
    }
    return {};
}

// the profile's value: ufw writes a range with a colon
auto ufw_ports(const FirewallRule& rule) -> std::string {
    std::string text{};
    for (const auto& written : rule.ports) {
        const auto port = port_of(written);
        text += fmt::format("{}{}/{}", text.empty() ? "" : "|", range_text(*port, ':'), port->protocol);
    }
    return text;
}

auto in_xml(std::string_view text) -> std::string {
    std::string result{};
    for (const char ch : text) {
        switch (ch) {
        case '&': result += "&amp;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        default: result += ch;
        }
    }
    return result;
}

// whether a rule names the TCP port, or all of TCP
auto about_port(const FirewallRule& rule, int number) -> bool {
    return std::ranges::find(rule.protocols, "tcp"sv) != rule.protocols.end() || std::ranges::any_of(rule.ports, [&](const std::string& text) {
        const auto port = port_of(text);
        return port && port->protocol == "tcp"sv && port->first <= number && number <= port->last;
    });
}

}  // namespace

auto with_ssh_ports(Firewall firewall, const std::vector<std::vector<int>>& servers) noexcept -> Firewall {
    if (firewall.program == "none"sv || firewall.incoming == "allow"sv) {
        return firewall;
    }
    FirewallRule rule{};
    for (const auto port : servers | std::views::join) {
        const auto about = [&](const FirewallRule& own) { return about_port(own, port); };
        if (std::ranges::none_of(firewall.allow, about) && std::ranges::none_of(firewall.deny, about)) {
            rule.ports.push_back(fmt::format("{}/tcp", port));
        }
    }
    if (!rule.ports.empty()) {
        firewall.allow.push_back(std::move(rule));
    }
    return firewall;
}

auto check_firewall(const Firewall& firewall) noexcept -> std::string {
    if (firewall.program != "ufw"sv && firewall.program != "firewalld"sv && firewall.program != "none"sv) {
        return "`firewall`: `ufw`, `firewalld` or `none`";
    }
    if (firewall.incoming != "allow"sv && firewall.incoming != "deny"sv) {
        return "`firewall_incoming`: `allow` or `deny`";
    }
    if (firewall.program == "none"sv) {
        return firewall.customized() ? "`firewall`: with `none` there is no firewall for `firewall_incoming`, `firewall_allow` and `firewall_deny`" : "";
    }
    const bool ufw = firewall.program == "ufw"sv;
    std::vector<std::string_view> names{};
    for (const auto* rules : {&firewall.allow, &firewall.deny}) {
        const bool deny    = rules == &firewall.deny;
        const auto setting = deny ? "firewall_deny"sv : "firewall_allow"sv;
        for (const auto& rule : *rules) {
            if (const auto problem = problem_of(rule, deny, ufw); !problem.empty()) {
                return fmt::format("`{}`: {}{}", setting, rule.name.empty() || problem.starts_with("`name`"sv) ? "" : fmt::format("\"{}\": ", rule.name), problem);
            }
            if (ufw && !rule.name.empty() && ufw_ports(rule).size() > kLongestValue) {
                return fmt::format("`{}`: \"{}\": more ports than ufw takes in one rule", setting, rule.name);
            }
            if (!rule.name.empty() && std::ranges::find(names, rule.name) != names.end()) {
                return fmt::format("`{}`: \"{}\" is the name of another rule too", setting, rule.name);
            }
            names.emplace_back(rule.name);
        }
    }
    for (const auto& allowed : firewall.allow) {
        for (const auto& denied : firewall.deny) {
            const auto both = shared_matter(allowed, denied);
            if (both.empty()) {
                continue;
            }
            for (const auto& way : ways_of(allowed)) {
                if (std::ranges::any_of(ways_of(denied), [&](const Way& other) { return way.same(other); })) {
                    return fmt::format("`firewall_allow` and `firewall_deny` are both about {}{}{}", both,
                        way.from ? fmt::format(" from \"{}\"", way.from->text) : "", way.to ? fmt::format(" to \"{}\"", way.to->text) : "");
                }
            }
        }
    }
    return {};
}

auto check_firewall_names(const Firewall& firewall, const std::vector<std::string>& taken,
    const std::vector<std::string>& protocols) noexcept -> std::string {
    const bool ufw = firewall.program == "ufw"sv;
    for (const auto* rules : {&firewall.allow, &firewall.deny}) {
        const auto setting = rules == &firewall.deny ? "firewall_deny"sv : "firewall_allow"sv;
        for (const auto& rule : *rules) {
            // ufw keeps a name only for ports
            if (!rule.name.empty() && !(ufw && rule.ports.empty()) && std::ranges::find(taken, rule.name) != taken.end()) {
                return fmt::format("`{}`: \"{}\" is the name of a service {} knows already: give the rule another `name`", setting, rule.name, firewall.program);
            }
            for (const auto& protocol : rule.protocols) {
                if (std::ranges::find(protocols, protocol) == protocols.end()) {
                    return fmt::format("`{}`: `protocols`: no such protocol: \"{}\"", setting, protocol);
                }
            }
        }
    }
    return {};
}

auto firewall_packages(const Firewall& firewall, bool desktop) noexcept -> std::vector<std::string> {
    if (firewall.program == "ufw"sv) {
        return {"ufw", "ufw-extras"};
    }
    if (firewall.program == "firewalld"sv) {
        return desktop ? std::vector{"firewalld"s, "firewall-config"s} : std::vector{"firewalld"s};
    }
    return {};
}

auto describe(const FirewallRule& rule) noexcept -> std::string {
    const auto joined = [](const std::vector<std::string>& values) {
        std::string text{};
        for (const auto& value : values) {
            text += fmt::format("{}{}", text.empty() ? "" : ", ", value);
        }
        return text;
    };
    auto matter = joined(rule.ports);
    if (!rule.protocols.empty()) {
        matter += fmt::format("{}{}", matter.empty() ? "" : ", ", joined(rule.protocols));
    }
    if (matter.empty()) {
        matter = "everything";
    }
    auto text = rule.name.empty() ? matter : fmt::format("{} ({})", rule.name, matter);
    if (!rule.from.empty()) {
        text += fmt::format(" from {}", joined(rule.from));
    }
    if (!rule.to.empty()) {
        text += fmt::format(" to {}", joined(rule.to));
    }
    if (rule.limited) {
        text += rule.rate.empty() ? ", at most 5 in 30 seconds from one address" : fmt::format(", at most {}", rule.rate);
    }
    if (rule.reject) {
        text += ", with an answer";
    }
    return text;
}

auto ufw_profiles(const Firewall& firewall) noexcept -> std::string {
    std::string profiles{};
    for (const auto* rules : {&firewall.allow, &firewall.deny}) {
        for (const auto& rule : *rules) {
            if (!rule.name.empty() && !rule.ports.empty()) {
                // ufw takes no profile without a description
                profiles += fmt::format("{}[{}]\ntitle={}\ndescription={}\nports={}\n", profiles.empty() ? "" : "\n", rule.name, rule.name,
                    rule.description.empty() ? rule.name : rule.description, ufw_ports(rule));
            }
        }
    }
    return profiles;
}

auto ufw_commands(const Firewall& firewall) noexcept -> std::vector<std::vector<std::string>> {
    std::vector<std::vector<std::string>> commands{{"ufw", "default", firewall.incoming, "incoming"}};
    // each goes before all there are, so the last of them is given first
    for (const auto& single : singles_of(firewall, false) | std::views::reverse) {
        const auto& rule = *single.rule;
        std::vector<std::string> command{"ufw", "prepend", single.deny ? (rule.reject ? "reject" : "deny") : (rule.limited ? "limit" : "allow"),
            "from", single.way.from ? single.way.from->text : "any", "to", single.way.to ? single.way.to->text : "any"};
        if (single.matter == Matter::Ports && single.what.empty()) {
            command.insert(command.end(), {"app", rule.name});
        } else if (single.matter == Matter::Ports) {
            const auto port = port_of(single.what);
            command.insert(command.end(), {"port", range_text(*port, ':'), "proto", std::string{port->protocol}});
        } else if (single.matter == Matter::Protocol) {
            command.insert(command.end(), {"proto", std::string{single.what}});
        }
        // where no profile carries the name; ufw takes no straight quotation mark in a comment
        if (!rule.name.empty() && !(single.matter == Matter::Ports)) {
            auto comment = rule.name;
            for (const char ch : rule.description.empty() ? ""s : fmt::format(": {}", rule.description)) {
                comment += ch == '\'' ? "’"s : std::string{ch};
            }
            command.insert(command.end(), {"comment", std::move(comment)});
        }
        commands.push_back(std::move(command));
    }
    return commands;
}

auto firewalld_services(const Firewall& firewall) noexcept -> std::vector<std::pair<std::string, std::string>> {
    std::vector<std::pair<std::string, std::string>> services{};
    for (const auto* rules : {&firewall.allow, &firewall.deny}) {
        for (const auto& rule : *rules) {
            if (rule.name.empty()) {
                continue;
            }
            auto file = fmt::format("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<service>\n  <short>{}</short>\n", rule.name);
            if (!rule.description.empty()) {
                file += fmt::format("  <description>{}</description>\n", in_xml(rule.description));
            }
            for (const auto& text : rule.ports) {
                const auto port = port_of(text);
                file += fmt::format("  <port port=\"{}\" protocol=\"{}\"/>\n", range_text(*port, '-'), port->protocol);
            }
            for (const auto& protocol : rule.protocols) {
                file += fmt::format("  <protocol value=\"{}\"/>\n", protocol);
            }
            services.emplace_back(rule.name, file + "</service>\n");
        }
    }
    return services;
}

auto firewalld_commands(const Firewall& firewall) noexcept -> std::vector<std::vector<std::string>> {
    // The zone `trusted` accepts what no rule is about; `public`, firewalld's default, does not.
    const auto zone = firewall.incoming == "allow"sv ? "trusted"s : "public"s;
    const auto singles = singles_of(firewall, true);
    // A port that is let in for everybody goes into the zone's own lists, where firewall-config ticks it. The rules
    // with a priority come before those lists, so not where such a rule refuses a whole protocol.
    const bool in_lists = std::ranges::none_of(singles, [](const Single& single) {
        return single.deny && single.way.family().empty() && !single.rule->protocols.empty();
    });
    std::vector<std::string> services{};
    std::vector<std::string> ports{};
    std::vector<std::string> protocols{};
    std::vector<std::string> rules{};
    for (const auto& single : singles) {
        const auto& rule = *single.rule;
        const bool plain = !single.deny && !rule.limited && single.way.family().empty();
        if (plain && in_lists) {
            if (!rule.name.empty()) {
                services.push_back(fmt::format("--add-service={}", rule.name));
            } else if (single.matter == Matter::Ports) {
                ports.push_back(fmt::format("--add-port={}", single.what));
            } else {
                protocols.push_back(fmt::format("--add-protocol={}", single.what));
            }
            continue;
        }
        std::string about{};
        if (!single.way.family().empty()) {
            about += fmt::format(" family=\"{}\"", single.way.family());
        }
        if (single.way.from) {
            about += fmt::format(" source address=\"{}\"", single.way.from->text);
        }
        if (single.way.to) {
            about += fmt::format(" destination address=\"{}\"", single.way.to->text);
        }
        if (single.matter != Matter::Everything) {
            if (!rule.name.empty()) {
                about += fmt::format(" service name=\"{}\"", rule.name);
            } else if (single.matter == Matter::Ports) {
                const auto port = port_of(single.what);
                about += fmt::format(" port port=\"{}\" protocol=\"{}\"", range_text(*port, '-'), port->protocol);
            } else {
                about += fmt::format(" protocol value=\"{}\"", single.what);
            }
        }
        if (single.deny) {
            rules.push_back(about + (rule.reject ? " reject" : " drop"));
        } else if (rule.limited) {
            // what is over the limit would go on to the next rule, and to the zone, which may let it in
            rules.push_back(fmt::format("{} accept limit value=\"{}\"", about, rule.rate));
            rules.push_back(about + " drop");
        } else {
            rules.push_back(about + " accept");
        }
    }

    std::vector<std::vector<std::string>> commands{};
    const auto add = [&](const std::vector<std::string>& options) {
        if (!options.empty()) {
            std::vector<std::string> command{"firewall-offline-cmd", fmt::format("--zone={}", zone)};
            command.insert(command.end(), options.begin(), options.end());
            commands.push_back(std::move(command));
        }
    };
    add(services);
    add(ports);
    add(protocols);
    // the first with the lowest priority; those below 0 come before the zone's lists
    auto priority = -static_cast<int>(rules.size());
    for (auto& rule : rules) {
        rule = fmt::format("--add-rich-rule=rule priority=\"{}\"{}", priority++, rule);
    }
    add(rules);
    if (zone != "public"sv) {
        commands.push_back({"firewall-offline-cmd", fmt::format("--set-default-zone={}", zone)});
    }
    commands.push_back({"firewall-offline-cmd", "--check-config"});
    return commands;
}

}  // namespace headless
