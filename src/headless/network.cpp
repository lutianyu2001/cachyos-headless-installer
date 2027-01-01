// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/network.hpp"
#include "headless/files.hpp"

#include <algorithm>   // for contains, sort
#include <filesystem>  // for directory_iterator

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_view_literals;

namespace headless {

auto connection_in(const std::string& file, std::string_view content, std::string_view user) noexcept -> std::optional<Connection> {
    Connection connection{.file = file};
    std::string_view section{};
    std::string_view type{};
    for (const auto line : lines_of(content)) {
        const auto text = trimmed(line);
        if (text.starts_with('[')) {
            section = text;
        }
        if (section == "[.nmmeta]"sv && (text == "nm-generated=true"sv || text == "volatile=true"sv)) {
            return std::nullopt;
        }
        if (section == "[connection]"sv) {
            if (text.starts_with("id="sv)) {
                connection.name = text.substr("id="sv.size());
            } else if (text.starts_with("type="sv)) {
                type = text.substr("type="sv.size());
            } else if (text.starts_with("permissions=user:"sv)) {
                connection.content += fmt::format("permissions=user:{}:;\n", user);
                continue;
            }
        }
        connection.content += line;
        connection.content += '\n';
    }
    if (connection.name.empty() || type.empty() || type == "loopback"sv) {
        return std::nullopt;
    }
    return connection;
}

auto saved_connections(std::string_view user) noexcept -> std::vector<Connection> {
    std::vector<Connection> connections{};
    std::error_code failed{};
    // the second is where NetworkManager keeps those that other programs give it, as netplan does on Ubuntu
    for (const auto directory : {"/etc/NetworkManager/system-connections"sv, "/run/NetworkManager/system-connections"sv}) {
        for (const auto& entry : fs::directory_iterator{directory, failed}) {
            const auto file = entry.path().filename().string();
            if (!file.ends_with(".nmconnection"sv) || std::ranges::contains(connections, file, &Connection::file)) {
                continue;
            }
            if (auto connection = connection_in(file, read_file(entry.path().string()), user); connection) {
                connections.push_back(std::move(*connection));
            }
        }
    }
    std::ranges::sort(connections, {}, &Connection::name);
    return connections;
}

}  // namespace headless
