// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The directory everything is downloaded to, seen from outside the environment: what stock.hpp keeps in it is
// taken away again when the user stops the download, and belongs to the user where the program runs through sudo.

#include <cstdint>  // for uintmax_t

#include <sys/types.h>  // for ino_t

#include <expected>  // for expected
#include <map>       // for map
#include <string>    // for string

namespace headless {

class DownloadDirectory final {
 public:
    /// The directory at `path`, made where it is missing.
    [[nodiscard]] static auto open(const std::string& path) noexcept -> std::expected<DownloadDirectory, std::string>;

    /// Its absolute path.
    [[nodiscard]] auto path() const noexcept -> const std::string& { return m_path; }

    /// The day a download into it was last finished, as `2026-12-31`; empty when none was.
    [[nodiscard]] auto finished_on() const noexcept -> std::string;

    /// How many bytes its files take.
    [[nodiscard]] auto size() const noexcept -> std::uintmax_t;

    /// Deletes what came into it since it was opened, and the directory itself when it was made then.
    void discard() const noexcept;

    /// Gives what came into it since it was opened to the user who started the program through sudo.
    void hand_over() const noexcept;

 private:
    std::string m_path{};
    // whether it came since the directory was opened: also a new file in the place of an older one
    [[nodiscard]] auto is_new(const std::string& path) const noexcept -> bool;

    // what was there already, and the number the file system had given it
    std::map<std::string, ino_t> m_before{};
    bool m_made{false};
};

/// Where the files go unless another place is named: beside the program.
[[nodiscard]] auto default_download_directory() noexcept -> std::string;

}  // namespace headless
