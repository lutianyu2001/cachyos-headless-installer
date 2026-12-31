// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/ask.hpp"
#include "headless/messages.hpp"

#include <termios.h>  // for termios, tcgetattr, tcsetattr
#include <unistd.h>   // for isatty, STDIN_FILENO

#include <cstdio>    // for fflush, stdout
#include <iostream>  // for cin

#include <fmt/format.h>

namespace headless {

namespace {

// Turns the echo off for as long as it lives. A signal that ends the wait for the person fails the read, and the
// echo comes back as this goes (signals.hpp).
class Silence final {
 public:
    Silence() noexcept {
        if (::tcgetattr(STDIN_FILENO, &m_saved) != 0) {
            return;
        }
        termios silent = m_saved;
        silent.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        m_silent = ::tcsetattr(STDIN_FILENO, TCSANOW, &silent) == 0;
    }
    ~Silence() {
        if (m_silent) {
            ::tcsetattr(STDIN_FILENO, TCSANOW, &m_saved);
        }
    }
    Silence(const Silence&)                    = delete;
    Silence(Silence&&)                         = delete;
    auto operator=(const Silence&) -> Silence& = delete;
    auto operator=(Silence&&) -> Silence&      = delete;

 private:
    termios m_saved{};
    bool m_silent{false};
};

auto read_line() noexcept -> std::optional<std::string> {
    std::string line{};
    if (!std::getline(std::cin, line)) {
        // a signal ends one read, not the ones after it
        std::cin.clear();
        return std::nullopt;
    }
    return line;
}

void prompt(std::string_view text) noexcept {
    fmt::print("{}", text);
    std::fflush(stdout);
}

}  // namespace

auto can_ask() noexcept -> bool {
    return ::isatty(STDIN_FILENO) != 0;
}

auto ask_line(std::string_view question) noexcept -> std::optional<std::string> {
    prompt(fmt::format("{}: ", question));
    return read_line();
}

auto ask_secret(std::string_view question, std::size_t shortest) noexcept -> std::optional<std::string> {
    const Silence silence{};
    while (true) {
        prompt(fmt::format("{}: ", question));
        auto secret = read_line();
        prompt("\nAgain: ");
        const auto again = read_line();
        prompt("\n");
        if (!secret || !again) {
            return std::nullopt;
        }
        if (secret->size() >= shortest && *secret == *again) {
            return secret;
        }
        warning(fmt::format("shorter than {} characters, or the two differ", shortest));
    }
}

auto confirmed(std::string_view question) noexcept -> bool {
    prompt(fmt::format("{} Type \"yes\" to go on: ", question));
    const auto answer = read_line();
    return answer && *answer == "yes";
}

}  // namespace headless
