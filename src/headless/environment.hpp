// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Where the install itself runs: among mounts and processes of its own, which all end with it, on a system that
// has CachyOS's tools. CachyOS's live system is such a system. Anywhere else the program downloads CachyOS's root
// file system (the image docker.io/cachyos/cachyos-v3), unpacks it into a directory of its own and runs there,
// with this computer's devices; the system it was started on gets nothing installed.

#include "headless/target.hpp"

#include <expected>     // for expected
#include <functional>   // for function
#include <memory>       // for unique_ptr
#include <string>       // for string
#include <string_view>  // for string_view

namespace headless {

class Environment final {
 public:
    /// Chooses the kind of environment and, where CachyOS's root file system is needed, unpacks it from the
    /// `downloads` directory: downloaded there first when `online`. What the environment prints also goes to the
    /// file open as `log`. With `any_computer` it is never this system itself.
    [[nodiscard]] static auto make(int log, const std::string& downloads, bool online, bool any_computer) noexcept
        -> std::expected<std::unique_ptr<Environment>, std::string>;

    /// Runs `work` in the environment and gives its status; 128 and the signal's number when it was killed.
    /// Without `network`, nothing it starts has one. The download directory is at `kDownloads` below `shared`.
    [[nodiscard]] auto run(const std::function<int()>& work, bool network = true) noexcept -> int;

    /// Whether this system itself is the environment.
    [[nodiscard]] auto direct() const noexcept -> bool { return !m_root; }
    /// A directory that is at the same path inside the environment and outside it.
    [[nodiscard]] auto shared() const noexcept -> const std::string& { return m_shared.path(); }

 private:
    Environment() noexcept = default;

    WorkDirectory m_shared{};
    // CachyOS's root file system, where this system is not the environment
    std::unique_ptr<WorkDirectory> m_root{};
    std::string m_downloads{};
    int m_log{-1};
};

/// The image downloaded last takes the place of the one before it in the download directory: once everything else is
/// there too.
void keep_newest_image(const std::string& downloads) noexcept;

/// Whether what an install downloads can be reached from here.
[[nodiscard]] auto online() noexcept -> bool;

/// Whether this system keeps its files in memory, as one started from an installation medium does: what is
/// installed on it is gone after a restart.
[[nodiscard]] auto live_system() noexcept -> bool;

}  // namespace headless
