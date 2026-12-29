// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/messages.hpp"

#include <unistd.h>  // for isatty

#include <cstdio>   // for FILE, stdout, stderr
#include <cstdlib>  // for getenv
#include <string>   // for string

#include <fmt/format.h>

namespace headless {

namespace {

auto coloured(int fd) noexcept -> bool {
    if (::isatty(fd) == 0) {
        return false;
    }
    if (const char* no_colour = std::getenv("NO_COLOR"); no_colour != nullptr && *no_colour != '\0') {
        return false;
    }
    const char* term = std::getenv("TERM");
    return term != nullptr && std::string_view{term} != "dumb";
}

void print(std::FILE* to, int fd, std::string_view colour, std::string_view mark, std::string_view text) noexcept {
    if (coloured(fd)) {
        fmt::print(to, "\033[1;{}m{}\033[0m\033[1m {}\033[0m\n", colour, mark, text);
    } else {
        fmt::print(to, "{} {}\n", mark, text);
    }
    std::fflush(to);
}

}  // namespace

void msg(std::string_view text) noexcept { print(stdout, STDOUT_FILENO, "32", "==>", text); }
void msg2(std::string_view text) noexcept { print(stdout, STDOUT_FILENO, "34", "  ->", text); }
void warning(std::string_view text) noexcept { print(stderr, STDERR_FILENO, "33", "==> WARNING:", text); }
void error(std::string_view text) noexcept { print(stderr, STDERR_FILENO, "31", "==> ERROR:", text); }

}  // namespace headless
