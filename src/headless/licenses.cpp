// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/licenses.hpp"

#include "headless/run.hpp"

#include <unistd.h>  // for isatty

#include <cerrno>       // for errno, EPIPE
#include <csignal>      // for signal, SIGPIPE, SIG_IGN
#include <cstdio>       // for fwrite, fflush, popen, pclose
#include <cstdlib>      // for getenv, setenv
#include <string_view>  // for string_view

using namespace std::string_view_literals;

namespace headless {

namespace {

// cmake/Licenses.cmake writes it
constexpr unsigned char kLicenses[] = {
#embed <licenses.txt>
};

// whoever reads it may stop before the end: a pager that is left, `head`
auto write(std::FILE* out) noexcept -> bool {
    errno = 0;
    const bool written = std::fwrite(kLicenses, 1, sizeof(kLicenses), out) == sizeof(kLicenses) && std::fflush(out) == 0;
    return written || errno == EPIPE;
}

}  // namespace

auto print_licenses() noexcept -> bool {
    std::signal(SIGPIPE, SIG_IGN);
    // chosen as git chooses it: `PAGER`, where an empty one or `cat` means none, else less
    const char* named            = std::getenv("PAGER");
    const std::string_view pager = named != nullptr ? named : installed("less"sv) ? "less"sv : ""sv;
    if (::isatty(STDOUT_FILENO) == 1 && !pager.empty() && pager != "cat"sv) {
        // it ends at once where everything fits, and leaves the text on the screen
        ::setenv("LESS", "FRX", 0);
        if (auto* out = ::popen(pager.data(), "w"); out != nullptr) {
            const bool written = write(out);
            return ::pclose(out) == 0 && written;
        }
    }
    return write(stdout);
}

}  // namespace headless
