// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/packages.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/run.hpp"

#include <algorithm>  // for any_of, copy_if, find, none_of, sort, unique, transform
#include <array>      // for array
#include <filesystem>  // for create_directories, remove_all
#include <iterator>   // for back_inserter
#include <utility>    // for pair

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <yaml-cpp/yaml.h>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace fs = std::filesystem;

namespace headless {

namespace {

constexpr std::array<std::pair<std::string_view, std::string_view>, 16> kDesktopGroups{{
    {"kde"sv, "KDE-Desktop"sv},
    {"gnome"sv, "GNOME-Desktop"sv},
    {"xfce"sv, "Xfce4"sv},
    {"cinnamon"sv, "Cinnamon"sv},
    {"mate"sv, "MATE-Desktop"sv},
    {"lxqt"sv, "LXQT-Desktop"sv},
    {"lxde"sv, "LXDE-Desktop"sv},
    {"cosmic"sv, "Cosmic"sv},
    {"hyprland"sv, "Hyprland"sv},
    {"niri"sv, "Niri"sv},
    {"wayfire"sv, "Wayfire"sv},
    {"i3wm"sv, "i3-Window-Manager"sv},
    {"qtile"sv, "Qtile"sv},
    {"mangowm"sv, "MangoWM"sv},
    {"bspwm"sv, "bspwm"sv},
    {"openbox"sv, "Openbox"sv},
}};

// the login managers the desktops come with
constexpr std::array kLoginManagers{"plasma-login-manager"sv, "lightdm"sv, "sddm"sv, "gdm"sv, "lxdm"sv, "greetd"sv};

// unlocks KWallet's own store as the user logs in
constexpr auto kWalletLogin = "kwallet-pam"sv;

// a login manager, or a greeter one of them shows
auto of_login_screen(std::string_view package) noexcept -> bool {
    return package.contains("greeter"sv) || std::ranges::find(kLoginManagers, package) != kLoginManagers.end();
}

void sort_once(std::vector<std::string>& names) noexcept {
    std::ranges::sort(names);
    const auto repeated = std::ranges::unique(names);
    names.erase(repeated.begin(), repeated.end());
}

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

// A system that has no package, as the new one has none: pacman's records of it, for `--dbpath`. Asked for the system
// it runs in, pacman refuses what does not go together with a package that is installed there, as an older one on
// CachyOS's live system may not.
class EmptySystem final {
 public:
    explicit EmptySystem(const fs::path& beside) noexcept : m_path{beside.parent_path() / "empty-system"} {
        std::error_code failed{};
        fs::create_directories(m_path, failed);
        fs::create_directory_symlink("/var/lib/pacman/sync", m_path / "sync", failed);
    }
    ~EmptySystem() {
        std::error_code failed{};
        fs::remove_all(m_path, failed);
    }
    EmptySystem(const EmptySystem&)                    = delete;
    EmptySystem(EmptySystem&&)                         = delete;
    auto operator=(const EmptySystem&) -> EmptySystem& = delete;
    auto operator=(EmptySystem&&) -> EmptySystem&      = delete;

    [[nodiscard]] auto records() const noexcept -> std::string { return m_path.string(); }

 private:
    fs::path m_path{};
};

// whether CachyOS's repositories have the package, or something that provides it
auto available(const std::string& package, const EmptySystem& system) noexcept -> bool {
    return run({"pacman", "--dbpath", system.records(), "-Sp", package}, {.quiet = true}).ok();
}

// those of the packages that CachyOS's repositories do not have
auto missing_packages(const std::vector<std::string>& packages, const EmptySystem& system) noexcept -> std::vector<std::string> {
    if (packages.empty()) {
        return {};
    }
    // What pacman has to say about them all, in one look at the repositories. `$LOCALE` in a name stands for the
    // language, which is put in later.
    const auto complaints = [&](std::string_view how) {
        std::vector<std::string> command{"sh", "-c", "LC_ALL=C exec pacman \"$@\" 2>&1 > /dev/null", "pacman", "--dbpath", system.records(), std::string{how}};
        std::ranges::copy_if(packages, std::back_inserter(command), [](const std::string& package) { return !package.contains('$'); });
        return run(command).output;
    };
    if (auto missing = targets_not_found(complaints("-Sddp")); !missing.empty()) {
        return missing;
    }
    // one that is there may need one that is not; pacman names that one, and not who of these asked for it
    std::vector<std::string> missing{};
    if (complaints("-Sp").contains("could not satisfy dependencies"sv)) {
        std::ranges::copy_if(packages, std::back_inserter(missing), [&](const std::string& package) { return !package.contains('$') && !available(package, system); });
    }
    return missing;
}

// the packages a list of the installer names: its `"<PACKAGE>",` lines
auto names_listed(std::string_view lists) noexcept -> std::vector<std::string> {
    std::vector<std::string> names{};
    for (const auto line : lines_of(lists)) {
        const auto rest = trimmed(line);
        if (const auto end = rest.find('"', 1); rest.starts_with('"') && end != std::string_view::npos) {
            names.emplace_back(rest.substr(1, end - 1));
        }
    }
    return names;
}

// An excluded package that another one needs would be installed all the same: the error says which of the
// listed packages has to be left out with it, empty when there is none. pacman is asked what it would install
// for the lists. The packages the installer adds by itself (kernels, the boot loader's) are not among them.
auto excluded_but_needed(std::string_view lists, const Settings& settings, const EmptySystem& system) noexcept -> std::string {
    if (settings.excluded_packages.empty()) {
        return {};
    }
    const auto listed = names_listed(listed_packages(lists, settings.desktops));
    std::vector<std::string> command{"pacman", "--dbpath", system.records(), "--noconfirm", "-Sp", "--print-format", "%n"};
    command.insert(command.end(), listed.begin(), listed.end());
    const auto asked = run(command, {.quiet = true});
    if (!asked.ok()) {
        // pacman says what is wrong with the lists when it installs them
        return {};
    }
    std::vector<std::string> installed{};
    for (const auto line : lines_of(asked.output)) {
        installed.emplace_back(trimmed(line));
    }
    const auto dependents = [](const std::string& package) {
        return required_by(run({"env", "LC_ALL=C", "pacman", "-Sii", package}, {.quiet = true}).output);
    };
    for (const auto& package : settings.excluded_packages) {
        if (std::ranges::find(installed, package) == installed.end()) {
            continue;
        }
        const auto needing = listed_needing(package, listed, installed, dependents);
        if (needing.empty()) {
            return fmt::format("\"{}\" would be installed all the same, since another package needs it", package);
        }
        std::string names{};
        for (const auto& name : needing) {
            names += fmt::format("{}\"{}\"", names.empty() ? "" : ", ", name);
        }
        return fmt::format("\"{}\" would be installed all the same, since {} {} it: leave {} out too", package, names,
            needing.size() == 1 ? "needs" : "need", needing.size() == 1 ? "that" : "those");
    }
    return {};
}

}  // namespace

auto desktop_group(std::string_view desktop) noexcept -> std::string_view {
    const auto found = std::ranges::find(kDesktopGroups, desktop, &std::pair<std::string_view, std::string_view>::first);
    return found == kDesktopGroups.end() ? std::string_view{} : found->second;
}

auto group_packages(std::string_view groups_yaml, const std::vector<std::string>& desktops, const std::vector<std::string>& additional) noexcept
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
                unknown += fmt::format("{}\"{}\"", unknown.empty() ? "" : ", ", name);
            }
        }
        if (!unknown.empty()) {
            std::string offered{};
            for (const auto& group : groups) {
                if (!flag_of(group, "hidden") && !flag_of(group, "selected")) {
                    offered += fmt::format("{}\"{}\"", offered.empty() ? "" : ", ", text_of(group, "name"));
                }
            }
            return std::unexpected(fmt::format("no such group: {}. There are: {}", unknown, offered));
        }
        std::vector<std::string> packages{};
        for (const auto& group : groups) {
            const auto name = text_of(group, "name");
            take(group, flag_of(group, "selected") || std::ranges::any_of(desktops, [&](const std::string& desktop) { return !name.empty() && name == desktop_group(desktop); })
                            || std::ranges::find(additional, name) != additional.end(),
                packages);
        }
        std::erase(packages, std::string{});
        sort_once(packages);
        return packages;
    } catch (const std::exception& problem) {
        return std::unexpected(fmt::format("the graphical installer's list of package groups cannot be read: {}", problem.what()));
    }
}

auto listed_packages(std::string_view profiles, const std::vector<std::string>& desktops) noexcept -> std::string {
    std::string listed{};
    bool in_list{false};
    for (const auto line : lines_of(profiles)) {
        if (const auto section = section_of(line); !section.empty()) {
            in_list = section == "[base-packages]"sv || section == "[base-packages.desktop]"sv
                || std::ranges::any_of(desktops, [&](const std::string& desktop) { return section == fmt::format("[desktop.{}]", desktop); });
        }
        if (in_list) {
            listed += line;
            listed += '\n';
        }
    }
    return listed;
}

auto desktop_packages(std::string_view profiles, std::string_view groups_yaml, std::string_view desktop) noexcept -> std::vector<std::string> {
    const auto of_desktop = fmt::format("[desktop.{}]", desktop);
    std::string listed{};
    bool in_list{false};
    for (const auto line : lines_of(profiles)) {
        if (const auto section = section_of(line); !section.empty()) {
            in_list = section == of_desktop;
        }
        if (in_list) {
            listed += line;
            listed += '\n';
        }
    }
    auto packages = names_listed(listed);
    try {
        for (const auto& group : YAML::Load(std::string{groups_yaml})) {
            if (group.IsMap() && text_of(group, "platform") != "handheld"sv) {
                const auto name = text_of(group, "name");
                if (!name.empty() && name == desktop_group(desktop)) {
                    take(group, true, packages);
                }
            }
        }
    } catch (const std::exception&) {
        // `group_packages` reads the same text and says what is wrong with it
        packages.clear();
    }
    std::erase(packages, std::string{});
    sort_once(packages);
    return packages;
}

auto targets_not_found(std::string_view printed) noexcept -> std::vector<std::string> {
    constexpr auto said = "error: target not found: "sv;
    std::vector<std::string> names{};
    for (const auto line : lines_of(printed)) {
        if (line.starts_with(said)) {
            names.emplace_back(line.substr(said.size()));
        }
    }
    return names;
}

auto package_infos(std::string_view description) noexcept -> std::vector<PackageInfo> {
    std::vector<PackageInfo> infos{};
    for (const auto line : lines_of(description)) {
        const auto colon = line.find(" : ");
        if (colon == std::string_view::npos) {
            continue;
        }
        const auto key  = trimmed(line.substr(0, colon));
        const auto rest = line.substr(colon + 3);
        if (key == "Name"sv) {
            infos.push_back({.name = std::string{trimmed(rest)}});
        }
        if (infos.empty() || (key != "Provides"sv && key != "Conflicts With"sv && key != "Depends On"sv)) {
            continue;
        }
        auto& info = infos.back();
        auto& into = key == "Provides"sv ? info.provides : key == "Depends On"sv ? info.depends : info.conflicts;
        for (const auto& word : words_of(rest)) {
            if (const auto name = word.substr(0, word.find_first_of("<>=")); name != "None"sv) {
                into.push_back(name);
            }
        }
    }
    return infos;
}

auto fit_together(const std::vector<std::vector<std::string>>& desktops, const std::vector<PackageInfo>& infos) noexcept -> Together {
    const auto has = [](const std::vector<std::string>& names, const std::string& name) { return std::ranges::find(names, name) != names.end(); };
    const auto info_of = [&](const std::string& name) {
        const auto found = std::ranges::find(infos, name, &PackageInfo::name);
        return found == infos.end() ? PackageInfo{.name = name} : *found;
    };
    // whether `one` says that it cannot be installed beside `other`
    const auto refuses = [&](const PackageInfo& one, const PackageInfo& other) {
        return std::ranges::any_of(one.conflicts, [&](const std::string& what) { return what == other.name || has(other.provides, what); });
    };
    Together together{};
    std::vector<std::string> kept{desktops.empty() ? std::vector<std::string>{} : desktops.front()};
    for (std::size_t i = 1; i < desktops.size(); ++i) {
        const auto earlier = kept;
        for (const auto& package : desktops[i]) {
            if (has(earlier, package)) {
                continue;
            }
            const auto info  = info_of(package);
            const bool beside = std::ranges::none_of(earlier, [&](const std::string& name) {
                const auto other = info_of(name);
                return refuses(info, other) || refuses(other, info);
            });
            if (beside && !of_login_screen(package)) {
                kept.push_back(package);
                continue;
            }
            together.left_out.push_back(package);
            if (!beside && !of_login_screen(package)) {
                std::ranges::copy_if(info.depends, std::back_inserter(together.added), [&](const std::string& name) { return !of_login_screen(name); });
            }
        }
    }
    sort_once(together.left_out);
    sort_once(together.added);
    return together;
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
            return std::unexpected(fmt::format("\"{}\" is not among the packages that are installed", package));
        }
        changed = std::move(kept);
    }
    return changed;
}

auto required_by(std::string_view description) noexcept -> std::vector<std::string> {
    std::vector<std::string> names{};
    for (const auto line : lines_of(description)) {
        const auto colon = line.find(':');
        if (!line.starts_with("Required By"sv) || colon == std::string_view::npos) {
            continue;
        }
        auto rest = trimmed(line.substr(colon + 1));
        while (!rest.empty()) {
            const auto end = std::min(rest.find(' '), rest.size());
            if (const auto name = rest.substr(0, end); name != "None"sv) {
                names.emplace_back(name);
            }
            rest = trimmed(rest.substr(end));
        }
    }
    sort_once(names);
    return names;
}

auto listed_needing(const std::string& package, const std::vector<std::string>& listed,
    const std::vector<std::string>& installed,
    const std::function<std::vector<std::string>(const std::string&)>& dependents) noexcept -> std::vector<std::string> {
    const auto among = [](const std::vector<std::string>& names, const std::string& name) {
        return std::ranges::find(names, name) != names.end();
    };
    std::vector<std::string> needing{};
    std::vector<std::string> seen{package};
    std::vector<std::string> open{package};
    while (!open.empty()) {
        const auto name = std::move(open.back());
        open.pop_back();
        for (const auto& dependent : dependents(name)) {
            if (!among(installed, dependent) || among(seen, dependent)) {
                continue;
            }
            seen.push_back(dependent);
            // a listed one can be left out, so the search ends there
            (among(listed, dependent) ? needing : open).push_back(dependent);
        }
    }
    std::ranges::sort(needing);
    return needing;
}

auto write_package_lists(const Settings& settings, const std::string& lists, const std::string& index, const std::string& to) noexcept
    -> std::expected<void, std::string> {
    std::expected<std::string, std::string> profiles{lists};
    if (!settings.package_lists.empty() && !lists.contains("[base-packages.desktop]"sv)) {
        return std::unexpected(fmt::format("`package_lists`: not in the form of CachyOS's net-profiles.toml: {}", settings.package_lists));
    }
    const std::expected<std::string, std::string> groups{read_file(fmt::format("{}/{}", index, kPackageGroups))};
    if (profiles->empty() || groups->empty()) {
        return std::unexpected("the installers' lists of packages are not there"s);
    }
    auto wanted = group_packages(*groups, settings.desktops, settings.additional_package_groups);
    if (!wanted) {
        return std::unexpected(fmt::format("`additional_package_groups`: {}", wanted.error()));
    }
    const EmptySystem system{to};
    // The lists may name packages the repositories no longer have, with which pacman would install none.
    const auto leave_out = [&](std::vector<std::string>& packages) {
        const auto missing = missing_packages(packages, system);
        for (const auto& package : missing) {
            std::erase(packages, package);
            std::erase(*wanted, package);
            if (auto without = remove_packages(*profiles, {package}); without) {
                profiles = std::move(*without);
            }
            msg2(fmt::format("not in CachyOS's repositories, left out: {}", package));
        }
        return missing;
    };
    std::vector<std::vector<std::string>> of_desktops{};
    for (const auto& desktop : settings.desktops) {
        auto packages    = desktop_packages(*profiles, *groups, desktop);
        const auto named = packages.size();
        if (const auto missing = leave_out(packages); missing.size() * 2 > named) {
            return std::unexpected(fmt::format("`desktop`: CachyOS's repositories lack most of the packages of `{}`: {}", desktop, fmt::join(missing, " ")));
        }
        of_desktops.push_back(std::move(packages));
    }
    auto others = names_listed(listed_packages(*profiles, {}));
    others.insert(others.end(), wanted->begin(), wanted->end());
    sort_once(others);
    leave_out(others);
    Together together{};
    if (of_desktops.size() > 1) {
        std::vector<std::string> described{"env", "LC_ALL=C", "pacman", "-Si"};
        for (const auto& packages : of_desktops) {
            described.insert(described.end(), packages.begin(), packages.end());
        }
        // it fails for a name that is a group of packages, and describes the others all the same
        together = fit_together(of_desktops, package_infos(run(described, {.quiet = true}).output));
        for (const auto& package : together.left_out) {
            std::erase(*wanted, package);
            if (auto without = remove_packages(*profiles, {package}); without) {
                profiles = std::move(*without);
            }
        }
        wanted->insert(wanted->end(), together.added.begin(), together.added.end());
        sort_once(*wanted);
        if (!together.left_out.empty()) {
            msg2(fmt::format("left out beside the desktop {}: {}", settings.desktops.front(), fmt::join(together.left_out, " ")));
        }
    }
    // what the graphical installer adds for the boot loader, and for snapshots of btrfs in its menu
    std::string_view snapshots{};
    if (settings.boot_loader == "grub"sv) {
        wanted->insert(wanted->end(), {"grub-hook", "cachyos-grub-theme", "os-prober"});
        if (settings.list_other_systems) {
            // with it os-prober looks into a partition without mounting it
            wanted->emplace_back("fuse3");
        }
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

    // the firewall the settings name in place of the one CachyOS installs, wherever its lists have it
    for (const std::string package : {"ufw", "ufw-extras", "firewalld", "firewall-config"}) {
        std::erase(*wanted, package);
        if (auto without = remove_packages(*profiles, {package}); without) {
            profiles = std::move(*without);
        }
    }
    for (auto& package : firewall_packages(settings.firewall, settings.desktops.front() != "none"sv)) {
        wanted->push_back(std::move(package));
    }

    // its icon beside the clock and its timer come with it
    if (!settings.update_reminders) {
        std::erase(*wanted, "cachy-update");
        if (auto without = remove_packages(*profiles, {"cachy-update"}); without) {
            profiles = std::move(*without);
        }
    }

    // KWallet keeps nothing itself then
    const bool other_keyring = !settings.keyring.empty();
    if (other_keyring) {
        wanted->push_back(settings.keyring);
        std::erase(*wanted, kWalletLogin);
        if (auto without = remove_packages(*profiles, {std::string{kWalletLogin}}); without) {
            profiles = std::move(*without);
        }
    }

    // en_US.UTF-8 as packages name a language: en-us
    std::string language{settings.locale.substr(0, settings.locale.find('.'))};
    std::ranges::transform(language, language.begin(), [](char ch) {
        return ch == '_' ? '-' : static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    });
    // The installer has a list of its own for most desktops; the others get all their packages from the
    // graphical installer's group.
    const auto listed = listed_packages(*profiles, settings.desktops);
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
            if (!available(package, system)) {
                package = stem + language.substr(0, language.find('-'));
            }
        }
        if (listed.contains(fmt::format("\"{}\"", package))) {
            continue;
        }
        if (available(package, system)) {
            added.push_back(package);
        } else {
            msg2(fmt::format("not in CachyOS's repositories, left out: {}", package));
        }
    }
    // asked for before anything is formatted, so that a wrong name costs nothing
    for (const auto& package : settings.additional_packages) {
        if (!available(package, system)) {
            return std::unexpected(fmt::format("`additional_packages`: \"{}\" is not in CachyOS's repositories", package));
        }
        added.push_back(package);
    }
    auto with_added = add_packages(*profiles, added);
    if (!with_added) {
        return std::unexpected(std::move(with_added.error()));
    }
    auto excluded = settings.excluded_packages;
    // on none of the lists: the installer adds it by itself, unless told not to
    std::erase(excluded, kRecovery);
    if (other_keyring) {
        std::erase(excluded, kWalletLogin);
    }
    // left out already
    std::erase_if(excluded, [&](const std::string& package) { return std::ranges::find(together.left_out, package) != together.left_out.end(); });
    auto final_lists = remove_packages(*with_added, excluded);
    if (!final_lists) {
        return std::unexpected(fmt::format("`excluded_packages`: {}", final_lists.error()));
    }
    if (const auto needed = excluded_but_needed(*final_lists, settings, system); !needed.empty()) {
        return std::unexpected(fmt::format("`excluded_packages`: {}", needed));
    }
    if (!write_file(to, *final_lists)) {
        return std::unexpected(fmt::format("could not write \"{}\"", to));
    }
    std::string names{};
    for (const auto& package : added) {
        names += ' ';
        names += package;
    }
    msg2(fmt::format("added to the installer's lists:{}", names));
    return {};
}

auto firewall_names(const Settings& settings, const std::string& directory) noexcept -> std::expected<std::vector<std::string>, std::string> {
    const bool ufw = settings.firewall.program == "ufw"sv;
    std::vector<std::string> names{};
    std::vector<std::string> asked{"pacman", "-Sddp", "--print-format", "%f"};
    for (auto& package : firewall_packages(settings.firewall, false)) {
        asked.push_back(std::move(package));
    }
    const auto files = run(asked, {.quiet = true}).output;
    for (const auto name : lines_of(files)) {
        const auto file = fmt::format("{}/{}", directory, name);
        const auto read = ufw ? run({"bsdtar", "-xOf", file, "etc/ufw/applications.d/*"}, {.quiet = true}) : run({"bsdtar", "-tf", file}, {.quiet = true});
        for (const auto line : lines_of(read.output)) {
            // [KDE Connect], or usr/lib/firewalld/services/kdeconnect.xml
            constexpr auto services = "usr/lib/firewalld/services/"sv;
            constexpr auto ending   = ".xml"sv;
            if (ufw && line.starts_with('[') && line.contains(']')) {
                names.emplace_back(line.substr(1, line.find(']') - 1));
            } else if (!ufw && line.starts_with(services) && line.ends_with(ending)) {
                names.emplace_back(line.substr(services.size(), line.size() - services.size() - ending.size()));
            }
        }
    }
    if (names.empty()) {
        return std::unexpected(fmt::format("could not read the services {} comes with", settings.firewall.program));
    }
    if (ufw) {
        // it passes over a profile that has a name of these
        const auto known = names_in_database("/etc/services");
        names.insert(names.end(), known.begin(), known.end());
    }
    return names;
}

auto names_in_database(const std::string& file) noexcept -> std::vector<std::string> {
    std::vector<std::string> names{};
    const auto content = read_file(file);
    for (const auto line : lines_of(content)) {
        // <NAME> <NUMBER> <OTHER NAME>... # <COMMENT>
        const auto words = words_of(line.substr(0, line.find('#')));
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (i != 1) {
                names.push_back(words[i]);
            }
        }
    }
    return names;
}

}  // namespace headless
