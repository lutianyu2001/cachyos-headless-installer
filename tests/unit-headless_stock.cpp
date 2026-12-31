// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/stock.hpp"

#include <string>
#include <vector>

using namespace std::string_literals;
using Names = std::vector<std::string>;

TEST_CASE("servers in the index test") {
    const auto servers = headless::servers_in(
        "core\thttps://one.example/core/os/x86_64\ncore\thttps://two.example/core/os/x86_64\n"
        "extra\thttps://one.example/extra/os/x86_64\ncore\thttps://one.example/core/os/x86_64\nbroken\n\tnone\nempty\t\n");
    REQUIRE_EQ(servers.size(), 2);
    // in the order of the file, the best first, each once
    CHECK_EQ(servers.at("core"), Names{"https://one.example/core/os/x86_64", "https://two.example/core/os/x86_64"});
    CHECK_EQ(servers.at("extra"), Names{"https://one.example/extra/os/x86_64"});
    CHECK(headless::servers_in("").empty());
}

TEST_CASE("packages chwd asks for test") {
    SECTION("the options and their values are no packages") {
        CHECK_EQ(headless::packages_asked_for("--noconfirm --cachedir /var/cache/pacman/pkg -r / --config /etc/pacman.conf --needed -Sy nvidia-utils egl-wayland \n"),
            Names{"nvidia-utils", "egl-wayland"});
    }
    SECTION("several calls, each package once") {
        CHECK_EQ(headless::packages_asked_for("--config /etc/pacman.conf --needed -S mesa lib32-mesa \n--needed -S mesa vulkan-radeon \n"),
            Names{"mesa", "lib32-mesa", "vulkan-radeon"});
    }
    SECTION("what is removed is not installed") {
        CHECK(headless::packages_asked_for("--noconfirm -r / -Rdd nouveau-fw \n").empty());
        CHECK(headless::packages_asked_for("").empty());
    }
}

TEST_CASE("files in a database test") {
    const auto files = headless::files_in_database(
        "%FILENAME%\nless-1:692-1-x86_64.pkg.tar.zst\n\n%NAME%\nless\n\n%DESC%\nA pager\n\n"
        "%FILENAME%\nbash-5.3-1-x86_64_v3.pkg.tar.zst\n\n%NAME%\nbash\n");
    CHECK_EQ(files, Names{"less-1:692-1-x86_64.pkg.tar.zst", "bash-5.3-1-x86_64_v3.pkg.tar.zst"});
    CHECK(headless::files_in_database("%NAME%\nless\n").empty());
}

TEST_CASE("boot loader packages test") {
    headless::Settings settings{};
    const auto packages = [&](const std::string& boot_loader, const std::string& file_system) {
        settings.boot_loader      = boot_loader;
        settings.root_file_system = file_system;
        return headless::boot_loader_packages(settings);
    };
    CHECK_EQ(packages("grub", "btrfs"), Names{"grub", "efibootmgr", "dosfstools", "grub-btrfs", "grub-hook"});
    CHECK_EQ(packages("grub", "ext4"), Names{"grub", "efibootmgr", "dosfstools", "grub-hook"});
    CHECK_EQ(packages("grub", "zfs"), Names{"grub", "efibootmgr", "dosfstools"});
    CHECK_EQ(packages("systemd-boot", "btrfs"), Names{"systemd-boot-manager"});
    CHECK_EQ(packages("refind", "xfs"), Names{"refind-theme-nord"});
    CHECK_EQ(packages("limine", "btrfs"), Names{"limine-mkinitcpio-hook", "cachyos-snapper-support", "limine-snapper-sync"});
    CHECK_EQ(packages("limine", "xfs"), Names{"limine-mkinitcpio-hook"});
}

TEST_CASE("recovery image test") {
    headless::Settings settings{};
    settings.desktops = {"kde"};
    CHECK(headless::installs_recovery(settings));
    settings.excluded_packages = {"cachyos-fish-config", "cachyos-recovery"};
    CHECK_FALSE(headless::installs_recovery(settings));
    settings.excluded_packages.clear();
    settings.desktops = {"none"};
    CHECK_FALSE(headless::installs_recovery(settings));
}

TEST_CASE("desktop names test") {
    headless::Settings settings{};
    const auto names = [&](Names desktops) {
        settings.desktops = std::move(desktops);
        return headless::desktop_names(settings);
    };
    CHECK_EQ(names({"kde"}), "kde");
    CHECK_EQ(names({"kde", "xfce"}), "kde xfce");
    CHECK_EQ(names({"none"}), "");
    CHECK_EQ(names({"mangowm"}), "");
}

TEST_CASE("driver packages test") {
    const auto is_package = [](const std::string& name) {
        return name == "nvidia-dkms" || name == "linux-cachyos-nvidia" || name == "linux-cachyos-lts-nvidia" || name == "opencl-mesa";
    };
    const auto packages = headless::driver_packages(R"([nvidia]
packages = 'nvidia-utils egl-wayland'
conditional_packages = """
    for kernel in $(cat /usr/lib/modules/*/pkgbase); do
        echo "${kernel}-nvidia"
    done
    echo 'nvidia-dkms'
"""
[nvidia.prime]
packages = 'nvidia-prime'
[amd]
packages = 'vulkan-radeon'
[amd.old]
conditional_packages = 'echo "opencl-mesa"'
[nothing]
desc = 'none'
[cuda]
ai_sdk = true
packages = 'cuda'
)", {"linux-cachyos", "linux-cachyos-lts"}, is_package);
    // toml++ keeps the tables in the order of their names
    REQUIRE_EQ(packages.size(), 4);
    CHECK_EQ(packages[0], Names{"vulkan-radeon"});
    // what a profile below another one leaves out it has from that one
    CHECK_EQ(packages[1], Names{"vulkan-radeon", "opencl-mesa"});
    CHECK_EQ(packages[2], Names{"nvidia-utils", "egl-wayland", "linux-cachyos-nvidia", "linux-cachyos-lts-nvidia", "nvidia-dkms"});
    CHECK_EQ(packages[3], Names{"nvidia-prime", "linux-cachyos-nvidia", "linux-cachyos-lts-nvidia", "nvidia-dkms"});
    CHECK(headless::driver_packages("not [ toml", {}, is_package).empty());
}
