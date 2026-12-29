// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "install_observers.hpp"

#include <string_view>

using namespace std::string_view_literals;

TEST_CASE("messages that only read as errors are left out")
{
    tui::detail::FalseAlarms alarms{};
    CHECK(alarms.leaves_out("Cannot start unit with --now when systemd is not running, ignoring."sv));
    CHECK(alarms.leaves_out("Cannot set file attributes for '/var/log/journal', maybe due to incompatibility in specified attributes, previous=0x10001000, current=0x10001000, expected=0x10801000, ignoring."sv));
}

TEST_CASE("the two lines about the EFI system partition go together")
{
    tui::detail::FalseAlarms alarms{};
    CHECK(alarms.leaves_out("warning: directory permissions differ on /mnt/boot/"sv));
    CHECK(alarms.leaves_out("filesystem: 700  package: 755"sv));
    // the second alone belongs to another directory
    CHECK_FALSE(alarms.leaves_out("filesystem: 700  package: 755"sv));
    CHECK_FALSE(alarms.leaves_out("warning: directory permissions differ on /mnt/etc/"sv));
    CHECK_FALSE(alarms.leaves_out("filesystem: 700  package: 755"sv));
}

TEST_CASE("whatever else fails is shown")
{
    tui::detail::FalseAlarms alarms{};
    for (const auto line : {"error: command failed to execute correctly"sv, "error: failed to commit transaction (conflicting files)"sv,
             "warning: directory permissions differ on /mnt/boot/efi/"sv, "Cannot start unit"sv,
             "Cannot set file attributes for '/etc/passwd', ignoring."sv, ""sv}) {
        CHECK_FALSE(alarms.leaves_out(line));
    }
}
