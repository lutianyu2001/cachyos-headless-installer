// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// A signal that asks the program to end (the terminal's "Ctrl+C", `kill`) does not end it on the spot: it is
// remembered, what the program started is stopped, and the program takes back what it put on the computer
// before it leaves.

#include <sys/types.h>  // for pid_t

namespace headless {

/// From now on `SIGHUP`, `SIGINT` and `SIGTERM` are remembered. A read from the terminal that one of them
/// interrupts fails.
void watch_signals() noexcept;

/// The signal that came, 0 when none did.
[[nodiscard]] auto interrupted() noexcept -> int;

/// The signal that came is dealt with: the program goes on.
void forget_signal() noexcept;

/// The process to kill when such a signal comes, 0 for none.
void kill_on_signal(pid_t process) noexcept;

}  // namespace headless
