// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/signals.hpp"

#include <csignal>  // for sigaction, kill, sig_atomic_t

#include <initializer_list>  // for initializer_list

namespace headless {

namespace {

volatile std::sig_atomic_t g_signal{};  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
volatile pid_t g_process{};             // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

extern "C" void remember(int signal) {
    g_signal = signal;
    if (const pid_t process = g_process; process > 0) {
        ::kill(process, SIGKILL);
    }
}

}  // namespace

void watch_signals() noexcept {
    struct sigaction action{};
    action.sa_handler = remember;
    // no `SA_RESTART`: a read that waits for the person at the terminal returns
    for (const int signal : {SIGHUP, SIGINT, SIGTERM}) {
        ::sigaction(signal, &action, nullptr);
    }
}

auto interrupted() noexcept -> int {
    return g_signal;
}

void forget_signal() noexcept {
    g_signal = 0;
}

void kill_on_signal(pid_t process) noexcept {
    g_process = process;
    // one that came just before
    if (process > 0 && g_signal != 0) {
        ::kill(process, SIGKILL);
    }
}

}  // namespace headless
