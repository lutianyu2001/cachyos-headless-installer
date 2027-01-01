// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Running other programs from the part of the install that the program does itself: no shell in between, the
// arguments as they are.

#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace headless {

struct Outcome {
    int status{-1};
    // what the program wrote to its standard output, without the line break at the end
    std::string output{};

    [[nodiscard]] auto ok() const noexcept -> bool { return status == 0; }
};

struct RunOptions {
    // written to the program's standard input, which is closed after it
    std::string_view input{};
    // the program's error output is thrown away, for a question whose "no" is not an error
    bool quiet{false};
    // the program's standard output goes to ours, for a command whose progress is to be seen
    bool show{false};
    // the program is killed when a signal asks this one to end
    bool interruptible{false};
};

/// Runs `argv[0]`, looked up on `PATH`, and waits for it. Status 127 when it cannot be started.
[[nodiscard]] auto run(const std::vector<std::string>& argv, const RunOptions& options = {}) noexcept -> Outcome;

/// A program that is given its input piece by piece while it runs, as the unpacking of a download is.
class Feed final {
 public:
    /// With `capture`, what the program writes to its standard output is kept for `finish`: only for a program
    /// that writes after it has read all its input.
    explicit Feed(const std::vector<std::string>& argv, bool capture = false) noexcept;
    ~Feed();
    Feed(const Feed&)                    = delete;
    Feed(Feed&&)                         = delete;
    auto operator=(const Feed&) -> Feed& = delete;
    auto operator=(Feed&&) -> Feed&      = delete;

    [[nodiscard]] auto write(std::string_view data) noexcept -> bool;
    /// Ends the input and waits for the program.
    auto finish() noexcept -> Outcome;

 private:
    int m_process{-1};
    int m_input{-1};
    int m_output{-1};
};

/// Whether a program of that name is on `PATH`.
[[nodiscard]] auto installed(std::string_view program) noexcept -> bool;

}  // namespace headless
