// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/scripts.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/run.hpp"
#include "headless/stock.hpp"
#include "headless/target.hpp"

#include <sys/stat.h>  // for chmod

#include <filesystem>  // for create_directories, path, remove_all
#include <vector>      // for vector

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// in the download directory: the scripts' files, and the text of the scripts that have run into it
constexpr auto kFiles = "/scripts"sv;
constexpr auto kRan   = "/scripts-ran"sv;

// writes the script to `file`, to be run from there
auto put(const Script& script, const std::string& file) noexcept -> bool {
    return write_file(file, script.content, 0700) && ::chmod(file.c_str(), 0700) == 0;
}

// what a script is told of the install
auto told(const Script& script, const std::string& files) noexcept -> std::vector<std::string> {
    return {fmt::format("SCRIPT_WHEN={}", script.when), fmt::format("SCRIPT_FILES={}", files)};
}

auto failed_with(const Script& script, int status) noexcept -> std::unexpected<std::string> {
    return std::unexpected(fmt::format("the script \"{}\" failed (status {})", script.run, status));
}

}  // namespace

auto read_scripts(Settings& settings) noexcept -> std::expected<void, std::string> {
    for (auto& script : settings.scripts) {
        std::error_code failed{};
        if (!fs::is_regular_file(script.run, failed)) {
            return std::unexpected(fmt::format("`scripts`: no such file: {}", script.run));
        }
        script.content = read_file(script.run);
        if (script.content.empty()) {
            return std::unexpected(fmt::format("`scripts`: the file is empty or cannot be read: {}", script.run));
        }
    }
    return {};
}

auto run_download_scripts(const Settings& settings, const std::string& downloads, bool online) noexcept -> std::expected<void, std::string> {
    std::string texts{};
    for (const auto& script : settings.scripts) {
        if (script.when == "download"sv) {
            texts += fmt::format("{}\n{}\n", script.run.substr(script.run.rfind('/') + 1), script.content);
        }
    }
    if (texts.empty()) {
        return {};
    }
    const auto ran = fmt::format("{}{}", downloads, kRan);
    if (!online) {
        return read_file(ran) == texts
            ? std::expected<void, std::string>{}
            : std::unexpected("the scripts for `download` have not run into the download directory yet, and there is no connection to the internet"s);
    }

    std::error_code failed{};
    fs::remove(ran, failed);
    const auto files = fmt::format("{}{}", downloads, kFiles);
    fs::create_directories(files, failed);
    // not under /run, where programs may not be run from
    const WorkDirectory work{"/var/tmp"};
    if (!work.made() || failed) {
        return std::unexpected("could not make the directories of the scripts"s);
    }
    for (const auto& script : settings.scripts) {
        if (script.when != "download"sv) {
            continue;
        }
        msg2(fmt::format("running the script \"{}\"", script.run));
        const auto file = work.path() + "/script";
        if (!put(script, file)) {
            return std::unexpected(fmt::format("could not write \"{}\"", file));
        }
        std::vector<std::string> command{"env", "-C", fs::path{script.run}.parent_path().string()};
        command.append_range(told(script, files));
        command.push_back(file);
        if (const auto done = run(command, {.show = true, .interruptible = true}); !done.ok()) {
            return failed_with(script, done.status);
        }
    }
    return write_file(ran, texts) ? std::expected<void, std::string>{} : std::unexpected(fmt::format("could not write \"{}\"", ran));
}

auto run_scripts(const Settings& settings, std::string_view when, const std::string& shared, const std::string& root) noexcept
    -> std::expected<void, std::string> {
    // in the new system's own file system: programs may not be run from what is below /run
    constexpr auto directory = "/var/tmp/cachyos-headless-installer"sv;
    const struct Place {
        std::string path;
        ~Place() {
            std::error_code failed{};
            fs::remove_all(path, failed);
        }
    } place{fmt::format("{}{}", root, directory)};

    const auto files = fmt::format("{}{}{}", shared, kDownloads, kFiles);
    for (const auto& script : settings.scripts) {
        if (script.when != when) {
            continue;
        }
        msg2(fmt::format("running the script \"{}\"", script.run));
        std::error_code failed{};
        fs::create_directories(files, failed);
        fs::create_directories(place.path, failed);
        fs::permissions(place.path, fs::perms::owner_all, failed);
        if (failed || !put(script, place.path + "/script")) {
            return std::unexpected("could not write the script into the new system"s);
        }
        std::vector<std::string> command{"arch-chroot", root, "env"};
        command.append_range(told(script, files));
        command.push_back(fmt::format("{}/script", directory));
        if (const auto done = run(command, {.show = true}); !done.ok()) {
            return failed_with(script, done.status);
        }
    }
    return {};
}

}  // namespace headless
