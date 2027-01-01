// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/prepare.hpp"
#include "headless/ask.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/run.hpp"
#include "headless/scripts.hpp"

#include <ranges>   // for views::drop
#include <utility>  // for move

#include <fmt/format.h>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// what a person is asked for a required setting the file leaves out
auto question_for(std::string_view name) noexcept -> std::string_view {
    if (name == "root"sv) {
        return "The partition to format and install onto (`PARTUUID=<...>` or a device such as /dev/nvme0n1p5)"sv;
    }
    if (name == "esp"sv) {
        return "The EFI system partition, which only gets the boot loader (`PARTUUID=<...>` or a device)"sv;
    }
    if (name == "host_name"sv) {
        return "The computer's host name"sv;
    }
    return "The user's login name"sv;
}

auto value_of(Settings& settings, std::string_view name) noexcept -> std::string& {
    if (name == "root"sv) {
        return settings.root;
    }
    if (name == "esp"sv) {
        return settings.esp;
    }
    if (name == "host_name"sv) {
        return settings.host_name;
    }
    return settings.user_name;
}

// asks for the required settings the file leaves out, each until its value has the right form
auto ask_missing(Settings& settings, const std::string& file, bool may_ask) noexcept -> std::expected<void, std::string> {
    const auto missing = missing_settings(settings);
    if (missing.empty()) {
        return {};
    }
    if (!may_ask) {
        return std::unexpected(fmt::format("`{}` has no value in \"{}\"{}", missing.front(), file,
            can_ask() ? "" : ", and there is no terminal to ask on"));
    }
    bool listed{false};
    for (const auto name : missing) {
        if (!listed && (name == "root"sv || name == "esp"sv)) {
            // the partitions there are, to choose from
            static_cast<void>(run({"lsblk", "-o", "NAME,SIZE,FSTYPE,LABEL,PARTUUID"}, {.show = true}));
            listed = true;
        }
        while (true) {
            auto answer = ask_line(question_for(name));
            if (!answer) {
                return std::unexpected(fmt::format("`{}` has no value in \"{}\", and none was typed", name, file));
            }
            if (answer->empty()) {
                continue;
            }
            if (const auto problem = check_setting(name, *answer); !problem.empty()) {
                warning(problem);
                continue;
            }
            value_of(settings, name) = std::move(*answer);
            break;
        }
    }
    return {};
}

// reads the file that `package_lists` names, which the install's environment does not see
auto read_package_lists(Settings& settings) noexcept -> std::expected<void, std::string> {
    const auto& lists = settings.package_lists;
    if (lists.empty() || is_address(lists)) {
        return {};
    }
    settings.package_lists_content = read_file(lists);
    return settings.package_lists_content.empty() ? std::unexpected(fmt::format("`package_lists`: no such file, or nothing in it: {}", lists))
                                                  : std::expected<void, std::string>{};
}

}  // namespace

auto prepare(const std::string& settings_file, const PrepareOptions& options) noexcept
    -> std::expected<Prepared, std::string> {
    auto loaded = load_settings(settings_file);
    if (!loaded) {
        return std::unexpected(std::move(loaded.error()));
    }
    Prepared prepared{.settings = std::move(*loaded)};
    auto& settings = prepared.settings;

    if (auto asked = ask_missing(settings, settings_file, !options.check_only && can_ask()); !asked) {
        return std::unexpected(std::move(asked.error()));
    }

    msg("Checking the settings and the partitions");
    if (settings.files.size() > 1) {
        std::string extended{};
        for (const auto& file : settings.files | std::views::drop(1)) {
            extended += fmt::format("{}\"{}\"", extended.empty() ? "" : ", then ", file);
        }
        msg2(fmt::format("settings: \"{}\", and what it leaves out from {}", settings.files.front(), extended));
    }
    if (auto checked = check_settings(settings); !checked) {
        return std::unexpected(std::move(checked.error()));
    }
    if (auto read = read_scripts(settings); !read) {
        return std::unexpected(std::move(read.error()));
    }
    if (auto read = read_package_lists(settings); !read) {
        return std::unexpected(std::move(read.error()));
    }
    prepared.download_only = options.download_only;
    prepared.any_computer  = options.any_computer || (options.download_only && !on_this_computer(settings));
    if (prepared.any_computer) {
        msg("What will be downloaded");
        msg2("for any computer: the partitions the settings name are not looked at, and the drivers for every device are taken along");
        msg2(fmt::format("the system: {}", system_named(settings)));
        show_scripts(settings);
        return prepared;
    }
    auto found = inspect(settings);
    if (!found) {
        return std::unexpected(fmt::format("{}{}", found.error(),
            on_this_computer(settings) ? "" : " (`--download-only` downloads for another computer)"));
    }
    prepared.target = std::move(*found);

    msg("What the install will do");
    show_plan(settings, prepared.target);
    if (options.check_only || options.download_only) {
        return prepared;
    }

    if (!options.yes && !can_ask()) {
        return std::unexpected("there is no terminal to confirm on: `--yes` installs without asking"s);
    }
    // declining is no error: it is said here, and the caller gets no message to print
    const auto declined = [] {
        msg("Stopped: nothing was changed");
        return std::unexpected(std::string{});
    };
    if (!options.yes) {
        const auto answer = ask_line("Type \"install\" to download everything and install as shown above, \"download\" to only download for now");
        if (answer && *answer == "download"sv) {
            prepared.download_only = true;
            return prepared;
        }
        if (!answer || *answer != "install"sv) {
            return declined();
        }
    }

    const auto no_terminal = [&](std::string_view name) {
        return std::unexpected(fmt::format("`{}` has no value in \"{}\", and there is no terminal to ask on", name, settings_file));
    };
    const bool only_root = settings.user_without_password;
    if (only_root ? settings.root_password_hash.empty() : settings.password_hash.empty()) {
        if (!can_ask()) {
            return no_terminal(only_root ? "root_password_hash"sv : "password_hash"sv);
        }
        // root's too, unless root has one of its own
        const auto whose = only_root ? "\"root\""s
            : settings.root_password_hash.empty()
            ? fmt::format("\"{}\" and \"root\"", settings.user_name)
            : fmt::format("\"{}\"", settings.user_name);
        auto password = ask_secret(fmt::format("Password for {}", whose), 1);
        if (!password) {
            return std::unexpected("no password was typed"s);
        }
        prepared.password = std::move(*password);
    }
    if (settings.encrypt_root && settings.encryption_passphrase.empty()) {
        if (!can_ask()) {
            return no_terminal("encryption_passphrase"sv);
        }
        auto passphrase = ask_secret("Passphrase that unlocks the disk when the computer starts", shortest_passphrase(settings));
        if (!passphrase) {
            return std::unexpected("no passphrase was typed"s);
        }
        prepared.passphrase = std::move(*passphrase);
    } else {
        prepared.passphrase = settings.encryption_passphrase;
    }

    if (options.yes) {
        return prepared;
    }
    const auto& target = prepared.target;
    auto formatted = fmt::format("\"{}\" ({}, now: {})", target.root_dev, target.size, target.holds);
    for (const auto& also : target.also_formatted) {
        formatted += fmt::format(" and \"{}\" ({}, now: {})", also.device, also.size, also.holds);
    }
    if (!confirmed(fmt::format("{} will be formatted: everything on {} is lost.", formatted, target.also_formatted.empty() ? "it" : "them"))) {
        return declined();
    }
    return prepared;
}

}  // namespace headless
