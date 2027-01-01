// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/settings.hpp"
#include "headless/files.hpp"

#include <algorithm>   // for all_of, find, none_of
#include <array>       // for array
#include <filesystem>  // for path, exists, absolute
#include <map>         // for map
#include <optional>    // for optional
#include <ranges>      // for views::reverse
#include <type_traits> // for is_same_v, remove_cvref_t
#include <utility>     // for pair, move
#include <variant>     // for variant, visit

#include <fmt/format.h>
#include <fmt/ranges.h>

#define TOML_EXCEPTIONS 0  // NOLINT(cppcoreguidelines-macro-usage)
// undefined behaviour on a malformed file otherwise
#define TOML_ASSERT(expr) static_cast<void>(0)  // NOLINT(cppcoreguidelines-macro-usage)
#define TOML_ASSUME(expr) static_cast<void>(0)  // NOLINT(cppcoreguidelines-macro-usage)
#include <toml++/toml.h>

namespace fs = std::filesystem;
using namespace std::string_view_literals;

namespace headless {

namespace {

using Member = std::variant<std::string Settings::*, bool Settings::*, std::vector<std::string> Settings::*>;

struct Field {
    std::string_view name;
    Member member;
};

// every key a settings file may hold, besides `extends`, `desktop`, `scripts` and the firewall's
const std::array kFields{
    Field{"root"sv, &Settings::root},
    Field{"esp"sv, &Settings::esp},
    Field{"host_name"sv, &Settings::host_name},
    Field{"user_name"sv, &Settings::user_name},
    Field{"full_name"sv, &Settings::full_name},
    Field{"password_hash"sv, &Settings::password_hash},
    Field{"root_password_hash"sv, &Settings::root_password_hash},
    Field{"autologin"sv, &Settings::autologin},
    Field{"user_shell"sv, &Settings::user_shell},
    Field{"locale"sv, &Settings::locale},
    Field{"numbers_dates_locale"sv, &Settings::numbers_dates_locale},
    Field{"keymap"sv, &Settings::keymap},
    Field{"keymap_variant"sv, &Settings::keymap_variant},
    Field{"timezone"sv, &Settings::timezone},
    Field{"kernels"sv, &Settings::kernels},
    Field{"boot_loader"sv, &Settings::boot_loader},
    Field{"root_file_system"sv, &Settings::root_file_system},
    Field{"encrypt_root"sv, &Settings::encrypt_root},
    Field{"encryption_passphrase"sv, &Settings::encryption_passphrase},
    Field{"boot_entry"sv, &Settings::boot_entry},
    Field{"additional_package_groups"sv, &Settings::additional_package_groups},
    Field{"additional_packages"sv, &Settings::additional_packages},
    Field{"excluded_packages"sv, &Settings::excluded_packages},
    Field{"ssh_host_keys"sv, &Settings::ssh_host_keys},
    Field{"root_uuid"sv, &Settings::root_uuid},
    Field{"kernel_parameters"sv, &Settings::kernel_parameters},
    Field{"system_log_max_size"sv, &Settings::system_log_max_size},
    Field{"save_kernel_crash_logs"sv, &Settings::save_kernel_crash_logs},
    Field{"fstab"sv, &Settings::fstab},
};

constexpr std::array kDesktops{"kde"sv, "xfce"sv, "gnome"sv, "cinnamon"sv, "mate"sv, "lxqt"sv, "lxde"sv,
    "cosmic"sv, "hyprland"sv, "niri"sv, "mangowm"sv, "wayfire"sv, "i3wm"sv, "qtile"sv, "bspwm"sv,
    "openbox"sv, "none"sv};
// the desktops tried together, the first being the default
constexpr std::array kTogether{"kde xfce"sv, "xfce kde"sv, "gnome xfce"sv, "niri kde"sv, "kde niri lxde"sv, "cosmic kde"sv, "kde cosmic"sv};
constexpr std::array kBootLoaders{"grub"sv, "systemd-boot"sv, "refind"sv, "limine"sv};
constexpr std::array kFileSystems{"btrfs"sv, "xfs"sv, "ext4"sv, "f2fs"sv, "zfs"sv};
constexpr std::array kShells{"/bin/bash"sv, "/bin/zsh"sv, "/usr/bin/zsh"sv, "/usr/bin/fish"sv};
constexpr std::array kBootEntries{"last"sv, "first"sv, "none"sv};

// "`a`, `b` or `c`"
template <std::size_t N>
auto listed(const std::array<std::string_view, N>& values) -> std::string {
    std::string text{};
    for (std::size_t i = 0; i < N; ++i) {
        if (i != 0) {
            text += (i + 1 == N) ? " or " : ", ";
        }
        text += fmt::format("`{}`", values[i]);
    }
    return text;
}

template <std::size_t N>
auto one_of(const std::array<std::string_view, N>& values, std::string_view value) -> bool {
    return std::ranges::find(values, value) != values.end();
}

constexpr auto lower(char ch) -> bool { return ch >= 'a' && ch <= 'z'; }
constexpr auto upper(char ch) -> bool { return ch >= 'A' && ch <= 'Z'; }
constexpr auto digit(char ch) -> bool { return ch >= '0' && ch <= '9'; }
constexpr auto word(char ch) -> bool { return lower(ch) || upper(ch) || digit(ch) || ch == '_' || ch == '-'; }

// A size as journald takes it, which passes over one it cannot read: `500M` or `8G`, powers of 1,024.
constexpr auto log_size(std::string_view value) -> bool {
    if (value.size() < 2 || value.size() > 7 || value.front() == '0' || (value.back() != 'M' && value.back() != 'G')) {
        return false;
    }
    value.remove_suffix(1);
    return std::ranges::all_of(value, digit);
}

// what a value of the wrong kind should have been
struct Expected {
    auto operator()(std::string Settings::*) const -> std::string_view { return "a string in quotes"sv; }
    auto operator()(bool Settings::*) const -> std::string_view { return "`true` or `false`"sv; }
    auto operator()(std::vector<std::string> Settings::*) const -> std::string_view {
        return "a list of strings, such as `[\"a\", \"b\"]`"sv;
    }
};

auto assign(Settings& settings, const Field& field, const toml::node& node) -> bool {
    return std::visit([&](auto member) -> bool {
        using Kind = std::remove_cvref_t<decltype(settings.*member)>;
        if constexpr (std::is_same_v<Kind, std::string>) {
            const auto value = node.value<std::string>();
            if (!node.is_string() || !value) {
                return false;
            }
            settings.*member = *value;
        } else if constexpr (std::is_same_v<Kind, bool>) {
            const auto value = node.value<bool>();
            if (!node.is_boolean() || !value) {
                return false;
            }
            settings.*member = *value;
        } else {
            const auto* list = node.as_array();
            if (list == nullptr) {
                return false;
            }
            std::vector<std::string> values{};
            for (const auto& element : *list) {
                const auto value = element.value<std::string>();
                if (!element.is_string() || !value) {
                    return false;
                }
                values.push_back(*value);
            }
            settings.*member = std::move(values);
        }
        return true;
    },
        field.member);
}

// A string, or a list of them; nothing when it is something else.
auto strings_of(const toml::node& node) -> std::optional<std::vector<std::string>> {
    if (const auto value = node.value<std::string>(); node.is_string() && value) {
        return std::vector{*value};
    }
    const auto* list = node.as_array();
    if (list == nullptr) {
        return std::nullopt;
    }
    std::vector<std::string> values{};
    for (const auto& element : *list) {
        const auto value = element.value<std::string>();
        if (!element.is_string() || !value) {
            return std::nullopt;
        }
        values.push_back(*value);
    }
    return values;
}

// One key of a rule of the firewall: what it should have been, empty when it is right.
auto read_rule_key(FirewallRule& rule, std::string_view key, const toml::node& node) -> std::string_view {
    if (key == "name"sv || key == "description"sv) {
        const auto value = node.value<std::string>();
        if (!node.is_string() || !value || value->empty()) {
            return "a string in quotes"sv;
        }
        (key == "name"sv ? rule.name : rule.description) = *value;
        return {};
    }
    if (key == "reject"sv) {
        const auto value = node.value<bool>();
        if (!node.is_boolean() || !value) {
            return "`true` or `false`"sv;
        }
        rule.reject = *value;
        return {};
    }
    if (key == "limit"sv) {
        if (const auto value = node.value<bool>(); node.is_boolean() && value) {
            rule.limited = *value;
            return {};
        }
        const auto rate = node.value<std::string>();
        if (!node.is_string() || !rate || rate->empty()) {
            return "`true`, or with firewalld a rate such as `\"10/m\"`"sv;
        }
        rule.limited = true;
        rule.rate    = *rate;
        return {};
    }
    auto values = strings_of(node);
    // an empty list would read as "any"
    if (!values || values->empty()) {
        return "a string in quotes or a list of them, such as `[\"a\", \"b\"]`"sv;
    }
    (key == "ports"sv ? rule.ports : key == "protocols"sv ? rule.protocols : key == "from"sv ? rule.from : rule.to) = std::move(*values);
    return {};
}

// The list of `firewall_allow` or `firewall_deny`: ports, and rules that say more. The error comes without the file.
auto read_rules(const toml::node& node, std::string_view setting) -> std::expected<std::vector<FirewallRule>, std::string> {
    constexpr std::array keys{"name"sv, "description"sv, "ports"sv, "protocols"sv, "from"sv, "to"sv, "limit"sv, "reject"sv};
    const auto wrong = [&](const toml::node& where, std::string_view text) {
        return std::unexpected(fmt::format("line {}: `{}`{}", where.source().begin.line, setting, text));
    };
    constexpr auto takes = " takes a list of ports and rules, such as `[\"22/tcp\", { name = \"web\", ports = [\"80/tcp\"] }]`"sv;
    const auto* list     = node.as_array();
    if (list == nullptr) {
        return wrong(node, takes);
    }
    std::vector<FirewallRule> rules{};
    for (const auto& element : *list) {
        FirewallRule rule{};
        if (const auto port = element.value<std::string>(); element.is_string() && port) {
            rule.ports.push_back(*port);
        } else if (const auto* table = element.as_table(); table != nullptr) {
            for (const auto& [key, value] : *table) {
                if (!one_of(keys, key.str())) {
                    return wrong(value, fmt::format(": a rule has no \"{}\"; it has {}", key.str(), listed(keys)));
                }
                if (const auto expected = read_rule_key(rule, key.str(), value); !expected.empty()) {
                    return wrong(value, fmt::format(": `{}` takes {}", key.str(), expected));
                }
            }
        } else {
            return wrong(element, takes);
        }
        rules.push_back(std::move(rule));
    }
    return rules;
}

// The entries of `scripts`, their files named from where `file` is. The error comes without the file.
auto read_script_entries(const toml::node& node, const std::string& file) -> std::expected<std::vector<Script>, std::string> {
    constexpr std::array times{"download"sv, "packages"sv, "end"sv};
    const auto wrong = [](const toml::node& where, std::string_view text) {
        return std::unexpected(fmt::format("line {}: {}", where.source().begin.line, text));
    };
    const auto* list = node.as_array();
    if (list == nullptr) {
        return wrong(node, "each script is written under `[[scripts]]`, with `when` and `run`");
    }
    std::vector<Script> scripts{};
    for (const auto& element : *list) {
        const auto* table = element.as_table();
        if (table == nullptr) {
            return wrong(element, "each script is written under `[[scripts]]`, with `when` and `run`");
        }
        Script script{};
        for (const auto& [key, value] : *table) {
            const auto name = key.str();
            if (name != "when"sv && name != "run"sv) {
                return wrong(value, fmt::format("a script has `when` and `run`, not \"{}\"; other settings go above the first `[[scripts]]`", name));
            }
            const auto text = value.value<std::string>();
            if (!value.is_string() || !text || text->empty()) {
                return wrong(value, fmt::format("`{}` takes a string in quotes", name));
            }
            (name == "when"sv ? script.when : script.run) = *text;
        }
        if (!one_of(times, script.when)) {
            return wrong(element, fmt::format("`when` of a script: {}", listed(times)));
        }
        if (script.run.empty()) {
            return wrong(element, "a script has no `run`, the file to run");
        }
        script.run = (fs::path{file}.parent_path() / script.run).lexically_normal().string();
        scripts.push_back(std::move(script));
    }
    return scripts;
}

// One settings file as it was read, and the files it extends, in the order it lists them.
struct Source {
    toml::table table{};
    std::vector<std::string> extended{};
};

// by the file's canonical path, so that a file reached twice is read once
using Sources = std::map<std::string, Source>;

constexpr auto kExtends = "extends"sv;

// The files that `extends` names in `file`, each from where `file` is.
auto extended_by(const std::string& file, const toml::table& table) -> std::expected<std::vector<std::string>, std::string> {
    const auto* node = table.get(kExtends);
    if (node == nullptr) {
        return {};
    }
    const auto named = strings_of(*node);
    if (!named) {
        return std::unexpected(fmt::format("\"{}\", line {}: `extends` takes a file in quotes, or a list of them such as `[\"a.toml\", \"b.toml\"]`",
            file, node->source().begin.line));
    }

    std::vector<std::string> files{};
    for (const auto& name : *named) {
        std::error_code failed{};
        const auto path = fs::path{name}.is_absolute() ? fs::path{name} : fs::path{file}.parent_path() / name;
        if (name.empty() || !fs::is_regular_file(path, failed)) {
            return std::unexpected(fmt::format("\"{}\", line {}: `extends` names a file that is not there: \"{}\"", file,
                node->source().begin.line, path.lexically_normal().string()));
        }
        files.push_back(fs::canonical(path, failed).string());
    }
    return files;
}

// Reads `file` and every file it extends, directly or through another. `open` holds the files whose `extends`
// led here.
auto read_sources(const std::string& file, Sources& sources, std::vector<std::string>& open) -> std::optional<std::string> {
    if (sources.contains(file)) {
        return std::nullopt;
    }
    auto parsed = toml::parse_file(file);
    if (!parsed) {
        const auto& problem = parsed.error();
        return fmt::format("\"{}\", line {}: {}", file, problem.source().begin.line, problem.description());
    }
    Source source{.table = std::move(parsed).table()};
    auto extended = extended_by(file, source.table);
    if (!extended) {
        return std::move(extended.error());
    }
    source.extended = std::move(*extended);

    open.push_back(file);
    for (const auto& parent : source.extended) {
        if (std::ranges::find(open, parent) != open.end()) {
            return fmt::format("\"{}\": `extends` names \"{}\", which in turn extends this file", file, parent);
        }
        if (auto problem = read_sources(parent, sources, open); problem) {
            return problem;
        }
    }
    open.pop_back();
    sources.emplace(file, std::move(source));
    return std::nullopt;
}

// `file` and all it extends, each once, a file before those it extends and those in the order `extends` lists
// them: the order in which Python puts a class and its bases (C3). A file's values come before those of every
// file after it.
auto precedence(const std::string& file, const Sources& sources) -> std::expected<std::vector<std::string>, std::string> {
    const auto& extended = sources.at(file).extended;
    std::vector<std::vector<std::string>> rows{};
    for (const auto& parent : extended) {
        auto row = precedence(parent, sources);
        if (!row) {
            return row;
        }
        rows.push_back(std::move(*row));
    }
    rows.push_back(extended);

    std::vector<std::string> order{file};
    for (;;) {
        std::erase_if(rows, [](const auto& row) { return row.empty(); });
        if (rows.empty()) {
            return order;
        }
        // the first file that no row puts behind another
        const auto later = [&](const std::string& candidate) {
            return std::ranges::any_of(rows, [&](const auto& row) { return std::find(row.begin() + 1, row.end(), candidate) != row.end(); });
        };
        const auto next = std::ranges::find_if(rows, [&](const auto& row) { return !later(row.front()); });
        if (next == rows.end()) {
            std::string firsts{};
            for (const auto& row : rows) {
                if (!firsts.contains(row.front())) {
                    firsts += fmt::format("{}\"{}\"", firsts.empty() ? "" : ", ", row.front());
                }
            }
            return std::unexpected(fmt::format("\"{}\": the files it extends cannot be put in one order, since each of {} "
                                               "has to come before another of them",
                file, firsts));
        }
        const auto chosen = next->front();
        order.push_back(chosen);
        for (auto& row : rows) {
            std::erase(row, chosen);
        }
    }
}

// Puts the values of one file into `settings`, over what is there.
auto apply(Settings& settings, const std::string& file, const toml::table& table) -> std::optional<std::string> {
    for (const auto& [key, node] : table) {
        const auto name = key.str();
        if (name == kExtends) {
            continue;
        }
        if (name == "firewall"sv || name == "firewall_incoming"sv) {
            const auto value = node.value<std::string>();
            if (!node.is_string() || !value) {
                return fmt::format("\"{}\", line {}: `{}` takes a string in quotes", file, node.source().begin.line, name);
            }
            (name == "firewall"sv ? settings.firewall.program : settings.firewall.incoming) = *value;
            continue;
        }
        if (name == "firewall_allow"sv || name == "firewall_deny"sv) {
            auto rules = read_rules(node, name);
            if (!rules) {
                return fmt::format("\"{}\", {}", file, rules.error());
            }
            (name == "firewall_allow"sv ? settings.firewall.allow : settings.firewall.deny) = std::move(*rules);
            continue;
        }
        if (name == "scripts"sv) {
            auto scripts = read_script_entries(node, file);
            if (!scripts) {
                return fmt::format("\"{}\", {}", file, scripts.error());
            }
            settings.scripts = std::move(*scripts);
            continue;
        }
        if (name == "desktop"sv) {
            auto desktops = strings_of(node);
            if (!desktops) {
                return fmt::format("\"{}\", line {}: `desktop` takes a string in quotes, or a list of them such as `[\"kde\", \"xfce\"]`",
                    file, node.source().begin.line);
            }
            settings.desktops = std::move(*desktops);
            continue;
        }
        const auto field = std::ranges::find(kFields, name, &Field::name);
        if (field == kFields.end()) {
            return fmt::format("\"{}\", line {}: no setting is named \"{}\"", file, key.source().begin.line, name);
        }
        if (!assign(settings, *field, node)) {
            return fmt::format("\"{}\", line {}: `{}` takes {}", file, node.source().begin.line, name,
                std::visit(Expected{}, field->member));
        }
        if (name == "ssh_host_keys"sv) {
            settings.ssh_host_keys_directory = fs::path{file}.parent_path().string();
        }
    }
    return std::nullopt;
}

}  // namespace

auto load_settings(const std::string& file) noexcept -> std::expected<Settings, std::string> {
    std::error_code failed{};
    if (!fs::is_regular_file(file, failed)) {
        return std::unexpected(fmt::format("no such file: {}", file));
    }
    const auto given = fs::canonical(file, failed).string();

    Sources sources{};
    std::vector<std::string> open{};
    if (auto problem = read_sources(given, sources, open); problem) {
        return std::unexpected(std::move(*problem));
    }
    auto order = precedence(given, sources);
    if (!order) {
        return std::unexpected(std::move(order.error()));
    }

    // the last in precedence first, so that each file's values replace those of the files it extends
    Settings settings{};
    for (const auto& source : *order | std::views::reverse) {
        if (auto problem = apply(settings, source, sources.at(source).table); problem) {
            return std::unexpected(std::move(*problem));
        }
    }
    settings.files = std::move(*order);
    return settings;
}

auto is_uuid(std::string_view value) noexcept -> bool {
    // 8-4-4-4-12 lower-case hexadecimal digits
    if (value.size() != 36) {
        return false;
    }
    for (std::size_t i = 0; i < value.size(); ++i) {
        const char ch = value[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (ch != '-') {
                return false;
            }
        } else if (!digit(ch) && !(ch >= 'a' && ch <= 'f')) {
            return false;
        }
    }
    return true;
}

auto check_setting(std::string_view name, std::string_view value) noexcept -> std::string {
    if (name == "root"sv || name == "esp"sv) {
        const bool by_partuuid = value.starts_with("PARTUUID="sv) && value.size() > "PARTUUID="sv.size();
        const bool by_device   = value.starts_with("/dev/"sv) && value.size() > "/dev/"sv.size();
        if (!by_partuuid && !by_device) {
            return fmt::format("`{}`: `PARTUUID=<...>` or a device such as \"/dev/nvme0n1p5\", not \"{}\"", name, value);
        }
    } else if (name == "user_name"sv) {
        const bool known_form = !value.empty() && (lower(value.front()) || value.front() == '_')
            && std::ranges::all_of(value, [](char ch) { return lower(ch) || digit(ch) || ch == '_' || ch == '-'; });
        if (!known_form || value == "root"sv) {
            return fmt::format("`user_name`: not a user name: {}", value);
        }
    } else if (name == "host_name"sv) {
        const bool known_form = !value.empty() && value.front() != '-'
            && std::ranges::all_of(value, [](char ch) { return lower(ch) || upper(ch) || digit(ch) || ch == '-'; });
        if (!known_form) {
            return fmt::format("`host_name`: only letters, digits and \"-\": {}", value);
        }
    }
    return {};
}

auto missing_settings(const Settings& settings) noexcept -> std::vector<std::string_view> {
    std::vector<std::string_view> missing{};
    if (settings.root.empty()) {
        missing.emplace_back("root"sv);
    }
    if (settings.esp.empty()) {
        missing.emplace_back("esp"sv);
    }
    if (settings.host_name.empty()) {
        missing.emplace_back("host_name"sv);
    }
    if (settings.user_name.empty()) {
        missing.emplace_back("user_name"sv);
    }
    return missing;
}

auto kernel_command_line(const Settings& settings) noexcept -> std::string {
    auto parameters = settings.kernel_parameters;
    if (settings.save_kernel_crash_logs) {
        // CachyOS's kernels are built not to write their last messages into the firmware's variables
        parameters += fmt::format("{}efi_pstore.pstore_disable=0", parameters.empty() ? "" : " ");
    }
    return parameters;
}

auto shortest_passphrase(const Settings& settings) noexcept -> std::size_t {
    // ZFS takes no shorter one
    return settings.root_file_system == "zfs"sv ? 8 : 1;
}

auto check_settings(const Settings& settings) noexcept -> std::expected<void, std::string> {
    const auto wrong = [](std::string text) { return std::unexpected(std::move(text)); };

    for (const auto name : missing_settings(settings)) {
        return wrong(fmt::format("`{}` has no value", name));
    }
    const std::array<std::pair<std::string_view, std::string_view>, 4> asked{{
        {"root"sv, settings.root},
        {"esp"sv, settings.esp},
        {"host_name"sv, settings.host_name},
        {"user_name"sv, settings.user_name},
    }};
    for (const auto& [name, value] : asked) {
        if (auto problem = check_setting(name, value); !problem.empty()) {
            return wrong(std::move(problem));
        }
    }
    if (settings.kernels.empty() || std::ranges::any_of(settings.kernels, [](const std::string& kernel) { return kernel.empty(); })) {
        return wrong("`kernels`: at least one kernel, such as `[\"linux-cachyos\"]`");
    }
    if (!one_of(kShells, settings.user_shell)) {
        return wrong(fmt::format("`user_shell`: {}", listed(std::array{"/bin/bash"sv, "/usr/bin/zsh"sv, "/usr/bin/fish"sv})));
    }
    if (!one_of(kBootEntries, settings.boot_entry)) {
        return wrong(fmt::format("`boot_entry`: {}", listed(kBootEntries)));
    }
    if (settings.full_name.find_first_of(":,="sv) != std::string::npos) {
        return wrong("`full_name`: without \":\", \",\" and \"=\"");
    }
    if (settings.keymap.empty() || !std::ranges::all_of(settings.keymap, word)) {
        return wrong(fmt::format("`keymap`: a layout such as `us` or `de`, not \"{}\"", settings.keymap));
    }
    if (!std::ranges::all_of(settings.keymap_variant, word)) {
        return wrong("`keymap_variant`: a variant such as `dvorak` or `nodeadkeys`");
    }
    const auto& desktops = settings.desktops;
    if (desktops.empty() || !std::ranges::all_of(desktops, [](const std::string& desktop) { return one_of(kDesktops, desktop); })) {
        return wrong(fmt::format("`desktop`: {}, or a list of them", listed(kDesktops)));
    }
    if (desktops.size() > 1 && !one_of(kTogether, fmt::format("{}", fmt::join(desktops, " ")))) {
        std::string together{};
        for (const auto names : kTogether) {
            together += fmt::format("{}[\"{}\"]", together.empty() ? "" : ", ", fmt::join(words_of(names), "\", \""));
        }
        return wrong(fmt::format("`desktop`: together there are {}", together));
    }
    if (settings.autologin && desktops.front() == "none"sv) {
        return wrong("`autologin`: there is no login screen to pass with `desktop = \"none\"`");
    }
    if (settings.autologin && desktops.front() == "cosmic"sv) {
        return wrong("`autologin`: the login screen that comes with `desktop = \"cosmic\"` cannot log in by itself");
    }
    if (!one_of(kBootLoaders, settings.boot_loader)) {
        return wrong(fmt::format("`boot_loader`: {}", listed(kBootLoaders)));
    }
    if (!one_of(kFileSystems, settings.root_file_system)) {
        return wrong(fmt::format("`root_file_system`: {}", listed(kFileSystems)));
    }
    if (settings.encryption_passphrase.contains('\n')) {
        return wrong("`encryption_passphrase`: one line");
    }
    const bool zfs = settings.root_file_system == "zfs"sv;
    if (zfs && settings.boot_loader == "grub"sv && settings.encrypt_root) {
        return wrong("`encrypt_root`: GRUB cannot start from an encrypted ZFS pool, take another `boot_loader` or "
                     "`root_file_system`");
    }
    if (zfs && !settings.root_uuid.empty()) {
        return wrong("`root_uuid`: a ZFS pool has no such UUID");
    }
    if (!settings.encryption_passphrase.empty() && settings.encryption_passphrase.size() < shortest_passphrase(settings)) {
        return wrong(fmt::format("`encryption_passphrase`: at least {} characters with `root_file_system = \"zfs\"`",
            shortest_passphrase(settings)));
    }
    if (auto problem = check_firewall(settings.firewall); !problem.empty()) {
        return wrong(std::move(problem));
    }
    for (const auto* packages : {&settings.additional_packages, &settings.excluded_packages}) {
        for (const auto name : {"ufw"sv, "firewalld"sv}) {
            if (std::ranges::find(*packages, name) != packages->end()) {
                return wrong(fmt::format("`{}`: which firewall is installed is said by `firewall`, not by naming \"{}\" here",
                    packages == &settings.additional_packages ? "additional_packages" : "excluded_packages", name));
            }
        }
    }
    if (const auto& size = settings.system_log_max_size; !size.empty() && !log_size(size)) {
        return wrong(fmt::format("`system_log_max_size`: a size such as `500M` or `8G`, not \"{}\"", size));
    }
    std::error_code failed{};
    if (fs::is_directory("/usr/share/zoneinfo", failed) && !fs::is_regular_file(fs::path{"/usr/share/zoneinfo"} / settings.timezone, failed)) {
        return wrong(fmt::format("`timezone`: no such time zone: {}", settings.timezone));
    }
    if (!settings.root_uuid.empty() && !is_uuid(settings.root_uuid)) {
        return wrong(fmt::format("`root_uuid`: not a UUID: {}", settings.root_uuid));
    }
    return {};
}

}  // namespace headless
