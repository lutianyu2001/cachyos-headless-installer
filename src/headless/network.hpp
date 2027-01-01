// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// NetworkManager's saved connections, which the new system can take over from the one the install runs on.

#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace headless {

/// A saved connection: the name its file has, the name NetworkManager shows, and the file's text, which may hold
/// passwords.
struct Connection {
    std::string file{};
    std::string name{};
    std::string content{};
};

/// The connection that the text of one of NetworkManager's files describes, as the new system gets it: one that was
/// for one user alone is for `user` there. Nothing for what NetworkManager made up by itself, such as the bridge of
/// a container program.
[[nodiscard]] auto connection_in(const std::string& file, std::string_view content, std::string_view user) noexcept -> std::optional<Connection>;

/// The connections saved on this system.
[[nodiscard]] auto saved_connections(std::string_view user) noexcept -> std::vector<Connection>;

}  // namespace headless
