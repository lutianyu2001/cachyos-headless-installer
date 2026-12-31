// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// What runs in the environment (environment.hpp): first everything that needs the internet, then the install itself,
// which does not.

#include "headless/prepare.hpp"

#include <string>  // for string

namespace headless {

struct Readying {
    // whether this system itself is the environment
    bool direct{false};
    // whether what is missing can be downloaded
    bool online{false};
    // this goes on with a preparation of this run that was interrupted: the lists of packages are new enough
    bool go_on{false};
};

/// Downloads everything, installs the programs the install calls, works out the packages, checks what can only be
/// checked here and rehearses the installation of the packages. `shared` is the directory both steps keep their
/// files in. The status is 0 when all is ready.
[[nodiscard]] auto make_ready(const Prepared& prepared, const std::string& shared, const Readying& how) noexcept -> int;

/// Formats the root partition and installs CachyOS onto it, without a network. The status is 0 when the system is
/// installed and set up.
[[nodiscard]] auto install_once(const Prepared& prepared, const std::string& shared) noexcept -> int;

}  // namespace headless
