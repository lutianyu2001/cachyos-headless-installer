// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/packages.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/run.hpp"

#include <algorithm>  // for find, sort, unique, transform
#include <array>      // for array
#include <utility>    // for pair

#include <cpr/cpr.h>
#include <fmt/format.h>
#include <yaml-cpp/yaml.h>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

constexpr auto kProfilesUrl = "https://raw.githubusercontent.com/CachyOS/New-Cli-Installer/master/net-profiles.toml"sv;
// the graphical installer's groups of packages, as its page "Additional packages" shows them
constexpr auto kGroupsUrl = "https://raw.githubusercontent.com/CachyOS/cachyos-calamares/cachyos/src/modules/netinstall/netinstall.yaml"sv;

constexpr std::array<std::pair<std::string_view, std::string_view>, 18> kDesktopGroups{{
    {"kde"sv, "KDE-Desktop"sv},
    {"gnome"sv, "GNOME-Desktop"sv},
    {"xfce"sv, "Xfce4"sv},
    {"cinnamon"sv, "Cinnamon"sv},
    {"mate"sv, "MATE-Desktop"sv},
    {"lxqt"sv, "LXQT-Desktop"sv},
    {"lxde"sv, "LXDE-Desktop"sv},
    {"budgie"sv, "Budgie-Desktop"sv},
    {"cosmic"sv, "Cosmic"sv},
    {"hyprland"sv, "Hyprland"sv},
    {"niri"sv, "Niri"sv},
    {"sway"sv, "Sway"sv},
    {"wayfire"sv, "Wayfire"sv},
    {"i3wm"sv, "i3-Window-Manager"sv},
    {"qtile"sv, "Qtile"sv},
    {"mangowm"sv, "MangoWM"sv},
    {"bspwm"sv, "bspwm"sv},
    {"openbox"sv, "Openbox"sv},
}};

auto text_of(const YAML::Node& node, const char* key) -> std::string {
    return node[key] && node[key].IsScalar() ? node[key].as<std::string>() : std::string{};
}

auto flag_of(const YAML::Node& node, const char* key) -> bool {
    return node[key] && node[key].IsScalar() && node[key].as<bool>(false);
}

// A group's packages when it is chosen, and those of the groups in it: one that says nothing about itself is
// chosen when the group it is in is.
void take(const YAML::Node& group, bool chosen, std::vector<std::string>& packages) {
    if (chosen && group["packages"] && group["packages"].IsSequence()) {
        for (const auto& package : group["packages"]) {
            if (package.IsMap()) {
                packages.push_back(text_of(package, "name"));
            } else if (package.IsScalar()) {
                packages.push_back(package.as<std::string>());
            }
        }
    }
    if (group["subgroups"] && group["subgroups"].IsSequence()) {
        for (const auto& inner : group["subgroups"]) {
            if (inner.IsMap()) {
                take(inner, inner["selected"] ? flag_of(inner, "selected") : chosen, packages);
            }
        }
    }
}

auto section_of(std::string_view line) noexcept -> std::string_view {
    const auto name = trimmed(line);
    return name.starts_with('[') ? name : std::string_view{};
}

// a line that names this package in a list: `"<PACKAGE>",` with a comment or without
auto names_package(std::string_view line, std::string_view package) noexcept -> bool {
    auto rest = trimmed(line);
    if (rest.size() < package.size() + 2 || rest.front() != '"' || rest.substr(1, package.size()) != package
        || rest[package.size() + 1] != '"') {
        return false;
    }
    rest.remove_prefix(package.size() + 2);
    if (rest.starts_with(',')) {
        rest.remove_prefix(1);
    }
    rest = trimmed(rest);
    return rest.empty() || rest.starts_with('#');
}

auto starts_list(std::string_view line) noexcept -> bool {
    auto rest = trimmed(line);
    if (!rest.starts_with("packages"sv)) {
        return false;
    }
    rest = trimmed(rest.substr("packages"sv.size()));
    return rest.starts_with('=') && trimmed(rest.substr(1)).starts_with('[');
}

auto download(std::string_view url) noexcept -> std::expected<std::string, std::string> {
    const auto answer = cpr::Get(cpr::Url{std::string{url}}, cpr::Timeout{std::chrono::seconds{60}});
    if (answer.status_code != 200) {
        return std::unexpected(fmt::format("could not download `{}`: {}", url,
            answer.status_code == 0 ? answer.error.message : fmt::format("HTTP status {}", answer.status_code)));
    }
    return answer.text;
}

// whether CachyOS's repositories have the package, or something that provides it
auto available(const std::string& package) noexcept -> bool {
    return run({"pacman", "-Sp", package}, {.quiet = true}).ok();
}

}  // namespace

auto desktop_group(std::string_view desktop) noexcept -> std::string_view {
    const auto found = std::ranges::find(kDesktopGroups, desktop, &std::pair<std::string_view, std::string_view>::first);
    return found == kDesktopGroups.end() ? std::string_view{} : found->second;
}

auto group_packages(std::string_view groups_yaml, std::string_view desktop_group, const std::vector<std::string>& additional) noexcept
    -> std::expected<std::vector<std::string>, std::string> {
    try {
        const auto document = YAML::Load(std::string{groups_yaml});
        if (!document.IsSequence()) {
            return std::unexpected("the graphical installer's list of package groups is not as expected"s);
        }
        std::vector<YAML::Node> groups{};
        for (const auto& group : document) {
            // the groups for handheld computers are not for these installs
            if (group.IsMap() && text_of(group, "platform") != "handheld"sv) {
                groups.push_back(group);
            }
        }
        std::string unknown{};
        for (const auto& name : additional) {
            const bool known = std::ranges::any_of(groups, [&](const YAML::Node& group) { return text_of(group, "name") == name; });
            if (!known) {
                unknown += fmt::format("{}`{}`", unknown.empty() ? "" : ", ", name);
            }
        }
        if (!unknown.empty()) {
            std::string offered{};
            for (const auto& group : groups) {
                if (!flag_of(group, "hidden") && !flag_of(group, "selected")) {
                    offered += fmt::format("{}`{}`", offered.empty() ? "" : ", ", text_of(group, "name"));
                }
            }
            return std::unexpected(fmt::format("no such group: {}. There are: {}", unknown, offered));
        }
        std::vector<std::string> packages{};
        for (const auto& group : groups) {
            const auto name = text_of(group, "name");
            take(group, flag_of(group, "selected") || (!desktop_group.empty() && name == desktop_group)
                            || std::ranges::find(additional, name) != additional.end(),
                packages);
        }
        std::erase(packages, std::string{});
        std::ranges::sort(packages);
        const auto repeated = std::ranges::unique(packages);
        packages.erase(repeated.begin(), repeated.end());
        return packages;
    } catch (const std::exception& problem) {
        return std::unexpected(fmt::format("the graphical installer's list of package groups cannot be read: {}", problem.what()));
    }
}

auto listed_packages(std::string_view profiles, std::string_view desktop) noexcept -> std::string {
    const auto of_desktop = fmt::format("[desktop.{}]", desktop);
    std::string listed{};
    bool in_list{false};
    for (const auto line : lines_of(profiles)) {
        if (const auto section = section_of(line); !section.empty()) {
            in_list = section == "[base-packages]"sv || section == "[base-packages.desktop]"sv || section == of_desktop;
        }
        if (in_list) {
            listed += line;
            listed += '\n';
        }
    }
    return listed;
}

auto add_packages(std::string_view profiles, const std::vector<std::string>& packages) noexcept
    -> std::expected<std::string, std::string> {
    std::string changed{};
    bool in_section{false};
    bool added{false};
    for (const auto line : lines_of(profiles)) {
        if (const auto section = section_of(line); !section.empty()) {
            in_section = section == "[base-packages.desktop]"sv;
        }
        changed += line;
        changed += '\n';
        if (in_section && !added && starts_list(line)) {
            for (const auto& package : packages) {
                changed += fmt::format("  \"{}\",\n", package);
            }
            added = true;
        }
    }
    if (!added) {
        return std::unexpected("could not add packages to the installer's lists: their form has changed"s);
    }
    return changed;
}

auto remove_packages(std::string_view profiles, const std::vector<std::string>& packages) noexcept
    -> std::expected<std::string, std::string> {
    std::string changed{profiles};
    for (const auto& package : packages) {
        std::string kept{};
        bool found{false};
        for (const auto line : lines_of(changed)) {
            if (names_package(line, package)) {
                found = true;
                continue;
            }
            kept += line;
            kept += '\n';
        }
        if (!found) {
            return std::unexpected(fmt::format("`{}` is not among the packages that are installed", package));
        }
        changed = std::move(kept);
    }
    return changed;
}

auto write_package_lists(const Settings& settings, const std::string& to) noexcept -> std::expected<void, std::string> {
    auto profiles = download(kProfilesUrl);
    if (!profiles) {
        return std::unexpected(std::move(profiles.error()));
    }
    const auto groups = download(kGroupsUrl);
    if (!groups) {
        return std::unexpected(groups.error());
    }
    auto wanted = group_packages(*groups, desktop_group(settings.desktop), settings.additional_package_groups);
    if (!wanted) {
        return std::unexpected(fmt::format("`additional_package_groups`: {}", wanted.error()));
    }
    // what the graphical installer adds for the boot loader, and for snapshots of btrfs in its menu
    std::string_view snapshots{};
    if (settings.boot_loader == "grub"sv) {
        wanted->insert(wanted->end(), {"grub-hook", "cachyos-grub-theme", "os-prober"});
        snapshots = "grub-btrfs-support"sv;
    } else if (settings.boot_loader == "systemd-boot"sv) {
        wanted->emplace_back("systemd-boot-manager");
    } else if (settings.boot_loader == "refind"sv) {
        wanted->emplace_back("refind");
        snapshots = "refind-btrfs"sv;
    } else {
        // the installer brings Limine with the package that makes its menu, which the graphical installer's
        // cannot be installed beside
        snapshots = "limine-snapper-sync"sv;
    }
    if (settings.root_file_system == "btrfs"sv && !snapshots.empty()) {
        wanted->insert(wanted->end(), {"snapper", "btrfs-assistant", std::string{snapshots}});
    }

    // `en_US.UTF-8` as packages name a language: `en-us`
    std::string language{settings.locale.substr(0, settings.locale.find('.'))};
    std::ranges::transform(language, language.begin(), [](char ch) {
        return ch == '_' ? '-' : static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    });
    // The installer has a list of its own for most desktops; the others get all their packages from the
    // graphical installer's group.
    const auto listed = listed_packages(*profiles, settings.desktop);
    if (!run({"pacman", "-Sy"}, {.quiet = true}).ok()) {
        return std::unexpected("`pacman` could not download the lists of CachyOS's repositories"s);
    }
    std::vector<std::string> added{};
    for (auto& package : *wanted) {
        // `kernels` says which
        if (package.starts_with("linux-cachyos"sv)) {
            continue;
        }
        // the package of the language, or of the language without its country
        if (const auto suffix = "$LOCALE"sv; package.ends_with(suffix)) {
            const auto stem = package.substr(0, package.size() - suffix.size());
            package         = stem + language;
            if (!available(package)) {
                package = stem + language.substr(0, language.find('-'));
            }
        }
        if (listed.contains(fmt::format("\"{}\"", package))) {
            continue;
        }
        if (available(package)) {
            added.push_back(package);
        } else {
            msg2(fmt::format("not in CachyOS's repositories, left out: `{}`", package));
        }
    }
    // asked for before anything is formatted, so that a wrong name costs nothing
    for (const auto& package : settings.additional_packages) {
        if (!available(package)) {
            return std::unexpected(fmt::format("`additional_packages`: `{}` is not in CachyOS's repositories", package));
        }
        added.push_back(package);
    }
    auto with_added = add_packages(*profiles, added);
    if (!with_added) {
        return std::unexpected(std::move(with_added.error()));
    }
    auto final_lists = remove_packages(*with_added, settings.excluded_packages);
    if (!final_lists) {
        return std::unexpected(fmt::format("`excluded_packages`: {}", final_lists.error()));
    }
    if (!write_file(to, *final_lists)) {
        return std::unexpected(fmt::format("could not write `{}`", to));
    }
    std::string names{};
    for (const auto& package : added) {
        names += ' ';
        names += package;
    }
    msg2(fmt::format("added to the installer's lists:{}", names));
    return {};
}

}  // namespace headless
