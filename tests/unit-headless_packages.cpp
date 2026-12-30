// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/files.hpp"
#include "headless/packages.hpp"

#include <stdlib.h>  // for mkstemp
#include <unistd.h>  // for close, unlink

#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <vector>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace {

// the forms the graphical installer's list has
constexpr auto kGroups = R"text(
- name: "Required (hidden)"
  hidden: true
  selected: true
  packages:
     - chwd
     - cachyos-hooks
- name: "Kernels (handheld)"
  hidden: true
  selected: true
  platform: "handheld"
  packages:
     - linux-cachyos-deckify
- name: "Common"
  selected: true
  subgroups:
      - name: "Network"
        packages:
           - networkmanager
           - name: iwd
             description: "wireless"
      - name: "Not by default"
        selected: false
        packages:
           - nmap
- name: "KDE-Desktop"
  selected: false
  packages:
     - plasma-desktop
     - chwd
  subgroups:
      - name: "Extras"
        packages:
           - kate
- name: "Xfce4"
  selected: false
  packages:
     - xfce4-session
- name: "Printing"
  selected: false
  packages:
     - system-config-printer
  subgroups:
      - name: "Drivers"
        selected: true
        packages:
           - cups
)text"sv;

constexpr auto kProfiles = R"text([base-packages]
packages = [
  "base",
  "linux-firmware", # all of it
]

[base-packages.desktop]
packages = [
  "firefox",
  "fish"
]

[desktop.kde]
packages = [
  "plasma-desktop",
]

[desktop.xfce]
packages = [
  "xfce4-session",
]
)text"sv;

}  // namespace

TEST_CASE("the graphical installer's groups")
{
    SECTION("what it chooses by itself")
    {
        const auto packages = headless::group_packages(kGroups, "", {});
        REQUIRE(packages.has_value());
        CHECK(*packages == std::vector{"cachyos-hooks"s, "chwd"s, "cups"s, "iwd"s, "networkmanager"s});
    }
    SECTION("with the desktop's group, each package once")
    {
        const auto packages = headless::group_packages(kGroups, "KDE-Desktop", {});
        REQUIRE(packages.has_value());
        CHECK(*packages == std::vector{"cachyos-hooks"s, "chwd"s, "cups"s, "iwd"s, "kate"s, "networkmanager"s, "plasma-desktop"s});
    }
    SECTION("with an additional group")
    {
        const auto packages = headless::group_packages(kGroups, "Xfce4", {"Printing"s});
        REQUIRE(packages.has_value());
        CHECK(*packages == std::vector{"cachyos-hooks"s, "chwd"s, "cups"s, "iwd"s, "networkmanager"s, "system-config-printer"s, "xfce4-session"s});
    }
    SECTION("a group chosen inside one that is not is installed, one not chosen inside one that is is not")
    {
        const auto packages = headless::group_packages(kGroups, "", {});
        REQUIRE(packages.has_value());
        CHECK(std::ranges::find(*packages, "cups"s) != packages->end());
        CHECK(std::ranges::find(*packages, "system-config-printer"s) == packages->end());
        CHECK(std::ranges::find(*packages, "nmap"s) == packages->end());
    }
    SECTION("a group there is not")
    {
        const auto packages = headless::group_packages(kGroups, "", {"Printing"s, "Games"s, "Kernels (handheld)"s});
        REQUIRE_FALSE(packages.has_value());
        CHECK(packages.error().contains("no such group: \"Games\", \"Kernels (handheld)\""));
        CHECK(packages.error().contains("There are: \"KDE-Desktop\", \"Xfce4\", \"Printing\""));
    }
    SECTION("text that is not such a list")
    {
        CHECK_FALSE(headless::group_packages("name: one group", "", {}).has_value());
        CHECK_FALSE(headless::group_packages("- [unclosed", "", {}).has_value());
    }
    SECTION("the group of each desktop")
    {
        CHECK(headless::desktop_group("kde") == "KDE-Desktop");
        CHECK(headless::desktop_group("i3wm") == "i3-Window-Manager");
        CHECK(headless::desktop_group("none").empty());
        CHECK(headless::desktop_group("ukui").empty());
    }
}

TEST_CASE("the installer's lists")
{
    SECTION("what is installed as it is")
    {
        const auto listed = headless::listed_packages(kProfiles, "kde");
        CHECK(listed.contains("\"base\""));
        CHECK(listed.contains("\"firefox\""));
        CHECK(listed.contains("\"plasma-desktop\""));
        CHECK_FALSE(listed.contains("\"xfce4-session\""));
        CHECK_FALSE(headless::listed_packages(kProfiles, "").contains("\"plasma-desktop\""));
    }
    SECTION("packages are added to the list for desktop systems")
    {
        const auto changed = headless::add_packages(kProfiles, {"kate"s, "cups"s});
        REQUIRE(changed.has_value());
        CHECK(changed->contains("[base-packages.desktop]\npackages = [\n  \"kate\",\n  \"cups\",\n  \"firefox\",\n"));
        // nowhere else
        CHECK(changed->find("\"kate\"") == changed->rfind("\"kate\""));
        CHECK_FALSE(headless::add_packages("[base-packages]\npackages = [\n]\n", {"kate"s}).has_value());
    }
    SECTION("packages are taken out, with a comma, a comment or neither")
    {
        const auto changed = headless::remove_packages(kProfiles, {"fish"s, "linux-firmware"s, "plasma-desktop"s});
        REQUIRE(changed.has_value());
        CHECK_FALSE(changed->contains("fish"));
        CHECK_FALSE(changed->contains("linux-firmware"));
        CHECK_FALSE(changed->contains("plasma-desktop"));
        CHECK(changed->contains("\"firefox\""));
        CHECK(changed->contains("\"base\""));
    }
    SECTION("a package that is in none of the lists")
    {
        const auto changed = headless::remove_packages(kProfiles, {"firefox"s, "fire"s});
        REQUIRE_FALSE(changed.has_value());
        CHECK(changed.error().contains("\"fire\""));
    }
}

TEST_CASE("an excluded package that another one needs")
{
    SECTION("what pacman says needs a package")
    {
        const auto description = "Repository      : extra\nName            : ufw\nDepends On      : iptables  python\n"
                                 "Required By     : ufw-extras  gufw\nOptional For    : plasma-firewall\n"sv;
        CHECK(headless::required_by(description) == std::vector{"gufw"s, "ufw-extras"s});
        CHECK(headless::required_by("Name            : gufw\nRequired By     : None\n").empty());
        // a package that two repositories have is described twice
        CHECK(headless::required_by("Required By     : b  a\n\nRequired By     : a  c\n") == std::vector{"a"s, "b"s, "c"s});
        CHECK(headless::required_by("").empty());
    }
    SECTION("which listed packages it is installed for")
    {
        const std::map<std::string, std::vector<std::string>> needs{
            {"ufw"s, {"gufw"s, "ufw-extras"s}},
            {"lib"s, {"middle"s, "other"s}},
            {"middle"s, {"top"s, "lib"s}},
            {"top"s, {"above"s}},
        };
        const auto dependents = [&](const std::string& package) {
            const auto found = needs.find(package);
            return found == needs.end() ? std::vector<std::string>{} : found->second;
        };
        const std::vector listed{"ufw-extras"s, "top"s, "above"s, "plain"s};
        const std::vector installed{"ufw"s, "ufw-extras"s, "lib"s, "middle"s, "top"s, "above"s, "plain"s};
        // gufw needs it too, but is not installed
        CHECK(headless::listed_needing("ufw"s, listed, installed, dependents) == std::vector{"ufw-extras"s});
        // through a package that is not listed, and no further up than the first listed one
        CHECK(headless::listed_needing("lib"s, listed, installed, dependents) == std::vector{"top"s});
        CHECK(headless::listed_needing("plain"s, listed, installed, dependents).empty());
    }
}

TEST_CASE("the names in a database of services or protocols")
{
    char file[] = "/tmp/unit-headless-names.XXXXXX";
    const int fd = ::mkstemp(file);
    REQUIRE(fd >= 0);
    ::close(fd);
    REQUIRE(headless::write_file(file, "# services\nssh  22/tcp\nhttp 80/tcp www WWW # the web\n\nesp 50 IPSEC-ESP\n"));
    CHECK(headless::names_in_database(file) == std::vector{"ssh"s, "http"s, "www"s, "WWW"s, "esp"s, "IPSEC-ESP"s});
    ::unlink(file);
}
