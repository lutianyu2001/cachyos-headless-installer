// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/download_directory.hpp"

#include <sys/stat.h>  // for lstat, stat
#include <unistd.h>    // for lchown

#include <charconv>      // for from_chars
#include <cstdlib>       // for getenv
#include <ctime>         // for localtime_r, strftime
#include <filesystem>    // for recursive_directory_iterator, remove
#include <optional>      // for optional
#include <string_view>   // for string_view
#include <system_error>  // for error_code
#include <vector>        // for vector

#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// everything below the directory, a directory before what is in it
auto entries_below(const std::string& directory) noexcept -> std::vector<std::string> {
    std::vector<std::string> entries{};
    std::error_code failed{};
    for (auto entry = fs::recursive_directory_iterator{directory, failed}; !failed && entry != fs::recursive_directory_iterator{}; entry.increment(failed)) {
        entries.push_back(entry->path().string());
    }
    return entries;
}

auto number_of(const std::string& path) noexcept -> ino_t {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0 ? info.st_ino : 0;
}

// a user or group id in what sudo tells the programs it starts
auto id_from_sudo(const char* name) noexcept -> std::optional<unsigned> {
    const char* value = std::getenv(name);  // NOLINT(concurrency-mt-unsafe)
    if (value == nullptr) {
        return std::nullopt;
    }
    const std::string_view text{value};
    unsigned id{};
    const auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), id);
    return problem == std::errc{} && end == text.data() + text.size() ? std::optional{id} : std::nullopt;
}

}  // namespace

auto DownloadDirectory::open(const std::string& path) noexcept -> std::expected<DownloadDirectory, std::string> {
    DownloadDirectory directory{};
    std::error_code failed{};
    const bool there = fs::is_directory(path, failed);
    fs::create_directories(path, failed);
    if (failed) {
        return std::unexpected(fmt::format("could not make the download directory \"{}\": {} (`--download-dir <DIR>` names another place)", path, failed.message()));
    }
    directory.m_path = fs::canonical(path, failed).string();
    if (failed) {
        return std::unexpected(fmt::format("could not find the download directory \"{}\": {}", path, failed.message()));
    }
    directory.m_made = !there;
    for (auto& entry : entries_below(directory.m_path)) {
        const auto number = number_of(entry);
        directory.m_before.emplace(std::move(entry), number);
    }
    return directory;
}

auto DownloadDirectory::is_new(const std::string& path) const noexcept -> bool {
    const auto found = m_before.find(path);
    return found == m_before.end() || found->second != number_of(path);
}

auto DownloadDirectory::finished_on() const noexcept -> std::string {
    // the last file of the index that is written
    struct stat info{};
    if (::stat((m_path + "/index/servers.tsv").c_str(), &info) != 0) {
        return {};
    }
    std::tm day{};
    std::string text(16, '\0');
    text.resize(::localtime_r(&info.st_mtime, &day) == nullptr ? 0 : std::strftime(text.data(), text.size(), "%Y-%m-%d", &day));
    return text;
}

auto DownloadDirectory::size() const noexcept -> std::uintmax_t {
    std::uintmax_t bytes{};
    std::error_code failed{};
    for (const auto& entry : entries_below(m_path)) {
        if (fs::is_regular_file(fs::symlink_status(entry, failed))) {
            bytes += fs::file_size(entry, failed);
        }
    }
    return bytes;
}

void DownloadDirectory::discard() const noexcept {
    const auto entries = entries_below(m_path);
    std::error_code failed{};
    // what is in a directory before the directory, which stays when something older is in it
    for (auto entry = entries.rbegin(); entry != entries.rend(); ++entry) {
        if (is_new(*entry)) {
            fs::remove(*entry, failed);
        }
    }
    if (m_made) {
        fs::remove(m_path, failed);
    }
}

void DownloadDirectory::hand_over() const noexcept {
    const auto user  = id_from_sudo("SUDO_UID");
    const auto group = id_from_sudo("SUDO_GID");
    if (!user || !group) {
        return;
    }
    // the file systems of many USB drives have no owners: there this does nothing
    const auto give = [&](const std::string& path) { static_cast<void>(::lchown(path.c_str(), *user, *group) == 0); };
    for (const auto& entry : entries_below(m_path)) {
        if (is_new(entry)) {
            give(entry);
        }
    }
    if (m_made) {
        give(m_path);
    }
}

auto default_download_directory() noexcept -> std::string {
    std::error_code failed{};
    const auto program = fs::read_symlink("/proc/self/exe", failed);
    return (failed ? fs::path{"."} : program.parent_path()) / "cachyos_downloads";
}

}  // namespace headless
