// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: ufw runs in a network namespace of its own, so that the host's firewall stays as it is;
// added `allow_kdeconnect_in_firewalld()`.

#include "gucc/firewall.hpp"
#include "gucc/io_utils.hpp"
#include "gucc/systemd_services.hpp"

#include <cstdint>  // for uint16_t

#include <algorithm>    // for transform
#include <iterator>     // for back_inserter
#include <ranges>       // for ranges::*
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

#include <fmt/compile.h>
#include <fmt/format.h>
#include <spdlog/spdlog.h>

using namespace std::string_view_literals;
using namespace std::string_literals;

namespace {

// A chroot shares the network of the host, and `ufw enable` loads its rules into the running kernel, so every command
// gets a network namespace of its own: the target's files are written, the host's firewall stays as it is.
// `ufw enable` has to come last: once enabled, ufw adds a rule to loaded chains, which the next namespace lacks.
auto run_ufw_commands(std::string_view root_mountpoint, const std::vector<std::string>& commands) noexcept -> gucc::Result<void> {
    if (auto res = gucc::services::enable_systemd_service("ufw"sv, root_mountpoint); !res) {
        return res;
    }
    for (const auto& command : commands) {
        if (auto res = gucc::utils::arch_chroot_or_error(fmt::format(FMT_COMPILE("unshare --net -- {}"), command), root_mountpoint, "configure ufw"sv); !res) {
            return res;
        }
    }
    return {};
}

}  // namespace

namespace gucc::firewall {

auto make_ufw_rules(const std::vector<std::uint16_t>& tcp_ports, const std::vector<std::uint16_t>& udp_ports) noexcept -> std::vector<std::string> {
    std::vector rules{
        "default deny incoming"s,
        "default allow outgoing"s,
    };
    std::ranges::transform(tcp_ports, std::back_inserter(rules), [](auto port) -> std::string {
        // TODO(vnepogodin): we should use non-default port
        // rate-limit SSH
        if (port == 22) {
            return "limit 22/tcp"s;
        }
        return fmt::format(FMT_COMPILE("allow {}/tcp"), port);
    });
    std::ranges::transform(udp_ports, std::back_inserter(rules), [](auto port) {
        return fmt::format(FMT_COMPILE("allow {}/udp"), port);
    });
    return rules;
}

auto configure_server_firewall(std::string_view root_mountpoint, const std::vector<std::uint16_t>& tcp_ports, const std::vector<std::uint16_t>& udp_ports) noexcept -> Result<void> {
    const auto rules = make_ufw_rules(tcp_ports, udp_ports);
    std::vector<std::string> commands;
    commands.reserve(rules.size() + 1);
    std::ranges::transform(rules, std::back_inserter(commands), [](auto&& rule) {
        return fmt::format(FMT_COMPILE("ufw {}"), rule);
    });
    commands.emplace_back("ufw --force enable"s);

    if (auto res = run_ufw_commands(root_mountpoint, commands); !res) {
        return res;
    }
    spdlog::info("server ufw configured on {} ({} tcp, {} udp ports)", root_mountpoint, tcp_ports.size(), udp_ports.size());
    return {};
}

auto enable_ufw(std::string_view root_mountpoint, bool allow_kdeconnect) noexcept -> Result<void> {
    std::vector commands{
        "ufw default deny incoming"s,
        "ufw default allow outgoing"s,
    };
    // enable default rule to allow kde connect
    if (allow_kdeconnect) {
        commands.emplace_back(R"(ufw allow "KDE Connect")"s);
    }
    commands.emplace_back("ufw --force enable"s);

    if (auto res = run_ufw_commands(root_mountpoint, commands); !res) {
        return res;
    }
    spdlog::info("ufw enabled on {} (kdeconnect={})", root_mountpoint, allow_kdeconnect);
    return {};
}

auto allow_kdeconnect_in_firewalld(std::string_view root_mountpoint) noexcept -> Result<void> {
    // `firewall-offline-cmd` only writes the zone's file, so it needs no network namespace
    if (auto res = gucc::utils::arch_chroot_or_error("firewall-offline-cmd --add-service=kdeconnect"sv, root_mountpoint, "configure firewalld"sv); !res) {
        return res;
    }
    spdlog::info("firewalld lets KDE Connect through on {}", root_mountpoint);
    return {};
}

}  // namespace gucc::firewall
