// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/run.hpp"
#include "headless/signals.hpp"

#include <fcntl.h>     // for open, O_RDONLY, O_WRONLY, O_CLOEXEC
#include <sys/wait.h>  // for waitpid, WIFEXITED, WEXITSTATUS, WTERMSIG
#include <unistd.h>    // for pipe2, fork, dup2, execvp, read, write, close, access

#include <cerrno>      // for errno, EINTR
#include <csignal>     // for signal, SIGPIPE, SIG_IGN
#include <cstdlib>     // for getenv
#include <filesystem>  // for path

namespace headless {

namespace {

void write_all(int fd, std::string_view data) noexcept {
    while (!data.empty()) {
        const auto written = ::write(fd, data.data(), data.size());
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        data.remove_prefix(static_cast<std::size_t>(written));
    }
}

}  // namespace

auto run(const std::vector<std::string>& argv, const RunOptions& options) noexcept -> Outcome {
    Outcome outcome{};
    if (argv.empty()) {
        return outcome;
    }
    int to_child[2]{-1, -1};    // NOLINT(cppcoreguidelines-avoid-c-arrays)
    int from_child[2]{-1, -1};  // NOLINT(cppcoreguidelines-avoid-c-arrays)
    if (::pipe2(to_child, O_CLOEXEC) != 0 || ::pipe2(from_child, O_CLOEXEC) != 0) {
        return outcome;
    }
    std::vector<char*> arguments{};
    arguments.reserve(argv.size() + 1);
    for (const auto& argument : argv) {
        arguments.push_back(const_cast<char*>(argument.c_str()));  // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }
    arguments.push_back(nullptr);

    const auto child = ::fork();
    if (child < 0) {
        return outcome;
    }
    if (child == 0) {
        ::dup2(to_child[0], STDIN_FILENO);
        if (!options.show) {
            ::dup2(from_child[1], STDOUT_FILENO);
        }
        if (options.quiet) {
            const int null = ::open("/dev/null", O_WRONLY | O_CLOEXEC);
            if (null >= 0) {
                ::dup2(null, STDERR_FILENO);
            }
        }
        ::execvp(arguments[0], arguments.data());
        ::_exit(127);
    }
    if (options.interruptible) {
        kill_on_signal(child);
    }
    ::close(to_child[0]);
    ::close(from_child[1]);
    // a program that does not read its input must not end this one
    auto* const before = std::signal(SIGPIPE, SIG_IGN);
    write_all(to_child[1], options.input);
    ::close(to_child[1]);
    std::signal(SIGPIPE, before);

    char buffer[4096];  // NOLINT(cppcoreguidelines-avoid-c-arrays)
    while (true) {
        const auto count = ::read(from_child[0], buffer, sizeof(buffer));
        if (count > 0) {
            outcome.output.append(buffer, static_cast<std::size_t>(count));
        } else if (count == 0 || errno != EINTR) {
            break;
        }
    }
    ::close(from_child[0]);

    int status = 0;
    while (::waitpid(child, &status, 0) < 0 && errno == EINTR) { }
    if (options.interruptible) {
        kill_on_signal(0);
    }
    outcome.status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    while (!outcome.output.empty() && outcome.output.back() == '\n') {
        outcome.output.pop_back();
    }
    return outcome;
}

Feed::Feed(const std::vector<std::string>& argv, bool capture) noexcept {
    int to_child[2]{-1, -1};    // NOLINT(cppcoreguidelines-avoid-c-arrays)
    int from_child[2]{-1, -1};  // NOLINT(cppcoreguidelines-avoid-c-arrays)
    if (argv.empty() || ::pipe2(to_child, O_CLOEXEC) != 0 || (capture && ::pipe2(from_child, O_CLOEXEC) != 0)) {
        return;
    }
    std::vector<char*> arguments{};
    for (const auto& argument : argv) {
        arguments.push_back(const_cast<char*>(argument.c_str()));  // NOLINT(cppcoreguidelines-pro-type-const-cast)
    }
    arguments.push_back(nullptr);
    m_process = ::fork();
    if (m_process == 0) {
        ::dup2(to_child[0], STDIN_FILENO);
        if (capture) {
            ::dup2(from_child[1], STDOUT_FILENO);
        }
        ::execvp(arguments[0], arguments.data());
        ::_exit(127);
    }
    ::close(to_child[0]);
    m_input = to_child[1];
    if (capture) {
        ::close(from_child[1]);
        m_output = from_child[0];
    }
    // a program that ends early must not end this one
    std::signal(SIGPIPE, SIG_IGN);
}

Feed::~Feed() {
    static_cast<void>(finish());
}

auto Feed::write(std::string_view data) noexcept -> bool {
    while (!data.empty()) {
        const auto written = ::write(m_input, data.data(), data.size());
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        data.remove_prefix(static_cast<std::size_t>(written));
    }
    return m_input >= 0;
}

auto Feed::finish() noexcept -> Outcome {
    Outcome outcome{};
    if (m_input >= 0) {
        ::close(m_input);
        m_input = -1;
    }
    if (m_output >= 0) {
        char buffer[4096];  // NOLINT(cppcoreguidelines-avoid-c-arrays)
        while (true) {
            const auto count = ::read(m_output, buffer, sizeof(buffer));
            if (count > 0) {
                outcome.output.append(buffer, static_cast<std::size_t>(count));
            } else if (count == 0 || errno != EINTR) {
                break;
            }
        }
        ::close(m_output);
        m_output = -1;
    }
    if (m_process > 0) {
        int status = 0;
        while (::waitpid(m_process, &status, 0) < 0 && errno == EINTR) { }
        outcome.status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        m_process = -1;
    }
    while (!outcome.output.empty() && outcome.output.back() == '\n') {
        outcome.output.pop_back();
    }
    return outcome;
}

auto installed(std::string_view program) noexcept -> bool {
    const char* path = std::getenv("PATH");
    std::string_view rest{path != nullptr ? path : "/usr/sbin:/usr/bin:/sbin:/bin"};
    while (!rest.empty()) {
        const auto end       = rest.find(':');
        const auto directory = rest.substr(0, end);
        rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
        if (directory.empty()) {
            continue;
        }
        const auto candidate = (std::filesystem::path{directory} / program).string();
        if (::access(candidate.c_str(), X_OK) == 0) {
            return true;
        }
    }
    return false;
}

}  // namespace headless
