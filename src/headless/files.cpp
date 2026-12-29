// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/files.hpp"

#include <fcntl.h>   // for open, O_WRONLY, O_CREAT, O_TRUNC, O_CLOEXEC
#include <unistd.h>  // for write, close

#include <algorithm>  // for find
#include <cerrno>     // for errno, EINTR
#include <fstream>    // for ifstream
#include <iterator>   // for istreambuf_iterator

using namespace std::string_view_literals;

namespace headless {

auto read_file(const std::string& path) noexcept -> std::string {
    std::ifstream file{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

auto write_file(const std::string& path, std::string_view content, mode_t mode) noexcept -> bool {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) {
        return false;
    }
    bool written{true};
    while (!content.empty()) {
        const auto count = ::write(fd, content.data(), content.size());
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            written = false;
            break;
        }
        content.remove_prefix(static_cast<std::size_t>(count));
    }
    return ::close(fd) == 0 && written;
}

auto lines_of(std::string_view text) noexcept -> std::vector<std::string_view> {
    std::vector<std::string_view> lines{};
    while (!text.empty()) {
        const auto end = text.find('\n');
        lines.push_back(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    return lines;
}

auto trimmed(std::string_view text) noexcept -> std::string_view {
    const auto blank = " \t\r\n"sv;
    const auto first = text.find_first_not_of(blank);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(blank) - first + 1);
}

auto words_of(std::string_view text) noexcept -> std::vector<std::string> {
    const auto blank = " \t\r\n"sv;
    std::vector<std::string> words{};
    while (true) {
        const auto first = text.find_first_not_of(blank);
        if (first == std::string_view::npos) {
            return words;
        }
        const auto last = text.find_first_of(blank, first);
        words.emplace_back(text.substr(first, last == std::string_view::npos ? last : last - first));
        if (last == std::string_view::npos) {
            return words;
        }
        text.remove_prefix(last);
    }
}

auto TextFile::load(const std::string& path) noexcept -> TextFile {
    TextFile file{.path = path};
    const auto content = read_file(path);
    for (const auto line : lines_of(content)) {
        file.lines.emplace_back(line);
    }
    return file;
}

auto TextFile::save() const noexcept -> bool {
    std::string content{};
    for (const auto& line : lines) {
        content += line;
        content += '\n';
    }
    return write_file(path, content);
}

auto TextFile::has(std::string_view line) const noexcept -> bool {
    return std::ranges::find(lines, line) != lines.end();
}

}  // namespace headless
