// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Small text files: read whole, changed line by line, written back.

#include <sys/types.h>  // for mode_t

#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace headless {

/// The file's content, empty when it cannot be read.
[[nodiscard]] auto read_file(const std::string& path) noexcept -> std::string;

/// Writes the file anew, with `mode` when it is made by this.
[[nodiscard]] auto write_file(const std::string& path, std::string_view content, mode_t mode = 0644) noexcept -> bool;

[[nodiscard]] auto lines_of(std::string_view text) noexcept -> std::vector<std::string_view>;
[[nodiscard]] auto trimmed(std::string_view text) noexcept -> std::string_view;
/// What whitespace separates.
[[nodiscard]] auto words_of(std::string_view text) noexcept -> std::vector<std::string>;

/// A text file as its lines.
struct TextFile {
    std::string path{};
    std::vector<std::string> lines{};

    [[nodiscard]] static auto load(const std::string& path) noexcept -> TextFile;
    /// Writes the lines back, each with a line break. The file keeps its owner and mode.
    [[nodiscard]] auto save() const noexcept -> bool;
    /// Whether a line is exactly this.
    [[nodiscard]] auto has(std::string_view line) const noexcept -> bool;
};

}  // namespace headless
