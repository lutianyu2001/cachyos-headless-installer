// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Making a file system on a partition.

#include <expected>     // for expected
#include <string>       // for string
#include <string_view>  // for string_view

namespace headless {

/// Makes a file system of `type` (`btrfs`, `xfs`, `ext4`, `f2fs` or `swap`) on a device, over what it holds. An
/// empty label is none.
[[nodiscard]] auto make_file_system(std::string_view type, const std::string& device, const std::string& uuid, const std::string& label = {}) noexcept -> bool;

/// Tries whether a file system of `type` can be mounted with `options`, on a small one made in `directory` for
/// that. The error is what `mount` says.
[[nodiscard]] auto try_options(std::string_view type, const std::string& options, const std::string& directory) noexcept -> std::expected<void, std::string>;

/// A UUID no file system has yet.
[[nodiscard]] auto new_uuid() noexcept -> std::string;

}  // namespace headless
