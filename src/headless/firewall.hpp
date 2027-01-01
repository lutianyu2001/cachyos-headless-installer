// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The firewall of the new system: what the settings say about it, whether the chosen firewall can do that, and
// what ufw and firewalld are told. Nothing here runs a program or writes a file.

#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for pair
#include <vector>       // for vector

namespace headless {

/// One entry of `firewall_allow` or `firewall_deny`. With neither ports nor protocols it is about everything that
/// comes from `from` or goes to `to`.
struct FirewallRule {
    std::string name{};
    std::string description{};
    // `<PORT>/<PROTOCOL>` or `<FIRST>-<LAST>/<PROTOCOL>`
    std::vector<std::string> ports{};
    // protocols that have no ports, or all of one that has
    std::vector<std::string> protocols{};
    // addresses or networks; empty: any
    std::vector<std::string> from{};
    std::vector<std::string> to{};
    // connections that come too fast are turned away: firewalld is given the rate, ufw has one of its own
    bool limited{false};
    std::string rate{};
    // a refused connection is answered instead of left without an answer
    bool reject{false};

    [[nodiscard]] auto operator==(const FirewallRule&) const -> bool = default;
};

struct Firewall {
    // `ufw`, `firewalld` or `none`
    std::string program{"ufw"};
    // what happens to a connection no rule is about: `allow` or `deny`
    std::string incoming{"deny"};
    std::vector<FirewallRule> allow{};
    std::vector<FirewallRule> deny{};

    /// Whether the settings change anything about the firewall as the installer sets it up.
    [[nodiscard]] auto customized() const noexcept -> bool { return incoming != "deny" || !allow.empty() || !deny.empty(); }
};

/// The firewall with the ports the SSH servers listen on let in. A port that one of the settings' rules is about is left
/// to those rules.
[[nodiscard]] auto with_ssh_ports(Firewall firewall, const std::vector<std::vector<int>>& servers) noexcept -> Firewall;

/// What is wrong with the settings, or beyond the chosen firewall; empty when nothing is.
[[nodiscard]] auto check_firewall(const Firewall& firewall) noexcept -> std::string;

/// What is wrong with the rules' names and protocols on the new system: `taken` are the names the firewall has
/// already, `protocols` the ones /etc/protocols knows. Empty when nothing is.
[[nodiscard]] auto check_firewall_names(const Firewall& firewall, const std::vector<std::string>& taken,
    const std::vector<std::string>& protocols) noexcept -> std::string;

/// The packages of the firewall; `desktop`: with the program that sets it up in a window.
[[nodiscard]] auto firewall_packages(const Firewall& firewall, bool desktop) noexcept -> std::vector<std::string>;

/// The rule in words, for the plan.
[[nodiscard]] auto describe(const FirewallRule& rule) noexcept -> std::string;

/// ufw's application profiles, one for each named rule with ports; empty when there is none.
[[nodiscard]] auto ufw_profiles(const Firewall& firewall) noexcept -> std::string;

/// The commands that give ufw the settings. They are for a ufw that is not enabled, and put the rules before those
/// it has. Of two rules for the same connection the first counts, so one for a narrower `from` comes before one for
/// a wider, then one for a narrower `to`, then one that refuses before one that lets in.
[[nodiscard]] auto ufw_commands(const Firewall& firewall) noexcept -> std::vector<std::vector<std::string>>;

/// firewalld's services, one for each named rule: its name and its file's content.
[[nodiscard]] auto firewalld_services(const Firewall& firewall) noexcept -> std::vector<std::pair<std::string, std::string>>;

/// The commands that write the settings into firewalld's files, the rules in the order `ufw_commands` has them.
[[nodiscard]] auto firewalld_commands(const Firewall& firewall) noexcept -> std::vector<std::vector<std::string>>;

}  // namespace headless
