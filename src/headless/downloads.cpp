// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/downloads.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/signals.hpp"

#include <algorithm>     // for all_of, sort
#include <array>         // for array
#include <charconv>      // for from_chars
#include <filesystem>    // for file_size
#include <set>           // for set
#include <system_error>  // for error_code, errc
#include <utility>       // for pair

#include <aria2l.h>
#include <fmt/format.h>

namespace fs = std::filesystem;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// the characters a kept name spells otherwise: the second one so that every name can be read back
constexpr std::array<std::pair<std::string_view, std::string_view>, 2> kSpelled{{{"%"sv, "%25"sv}, {":"sv, "%3A"sv}}};

auto is_sha256(std::string_view text) noexcept -> bool {
    return text.size() == 64 && std::ranges::all_of(text, [](char ch) { return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'); });
}

// a session of aria2l, which ends with this; what is unfinished then goes on in the next one
class Session final {
 public:
    explicit Session(const std::vector<aria2l_option>& options) noexcept
      : m_session{aria2l_new(options.data(), options.size(), nullptr, nullptr)} { }
    ~Session() {
        if (m_session != nullptr) {
            aria2l_shutdown(m_session, 0);
            aria2l_finish(m_session);
        }
    }
    Session(const Session&)                    = delete;
    Session(Session&&)                         = delete;
    auto operator=(const Session&) -> Session& = delete;
    auto operator=(Session&&) -> Session&      = delete;

    [[nodiscard]] auto get() const noexcept -> aria2l_session* { return m_session; }

 private:
    aria2l_session* m_session{};
};

// adds one file to the session; its id there, 0 on an error
auto add(const Session& session, const Download& download) noexcept -> std::uint64_t {
    std::vector<std::string> addresses{};
    for (const auto& server : download.servers) {
        addresses.push_back(fmt::format("{}/{}", server, download.name));
    }
    std::vector<const char*> uris{};
    for (const auto& address : addresses) {
        uris.push_back(address.c_str());
    }
    const auto name     = kept_name(download.name);
    const auto checksum = "sha-256=" + download.sha256;
    const auto length   = std::to_string(download.size);
    std::vector<aria2l_option> options{{"out", name.c_str()}};
    if (!download.sha256.empty()) {
        options.push_back({"checksum", checksum.c_str()});
    }
    if (download.size != 0) {
        options.push_back({"expected-length", length.c_str()});
    }
    return aria2l_add_uri(session.get(), uris.data(), uris.size(), options.data(), options.size(), -1);
}

}  // namespace

auto listed_packages(std::string_view printed, const std::function<std::vector<std::string>(const std::string&)>& servers_of) noexcept
    -> std::expected<std::vector<Download>, std::string> {
    std::vector<Download> downloads{};
    for (const auto line : lines_of(printed)) {
        if (line.empty()) {
            continue;
        }
        std::vector<std::string_view> fields{};
        for (auto rest = line;;) {
            const auto end = rest.find('\t');
            fields.push_back(rest.substr(0, end));
            if (end == std::string_view::npos) {
                break;
            }
            rest.remove_prefix(end + 1);
        }
        Download download{};
        const bool whole = fields.size() == 5 && !fields[0].empty() && !fields[1].empty() && !fields[1].contains('/') && is_sha256(fields[3]);
        if (whole) {
            const auto size    = fields[2];
            const auto* end    = size.data() + size.size();
            const auto [at, e] = std::from_chars(size.data(), end, download.size);
            if (e == std::errc{} && at == end) {
                download.name      = fields[1];
                download.sha256    = fields[3];
                download.signature = fields[4];
            }
        }
        if (download.name.empty()) {
            return std::unexpected(fmt::format("pacman described a package in a form this program does not know: \"{}\"", line));
        }
        download.servers = servers_of(std::string{fields[0]});
        if (download.servers.empty()) {
            return std::unexpected(fmt::format("the package repository \"{}\" has no server", fields[0]));
        }
        // pacman looks for it beside the package then
        const bool signature_apart = fields[4].empty();
        downloads.push_back(std::move(download));
        if (signature_apart) {
            downloads.push_back({.name = downloads.back().name + ".sig", .servers = downloads.back().servers});
        }
    }
    return downloads;
}

auto from_base64(std::string_view text) noexcept -> std::string {
    constexpr auto digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"sv;
    if (text.size() % 4 != 0) {
        return {};
    }
    for (int i = 0; i < 2 && text.ends_with('='); ++i) {
        text.remove_suffix(1);
    }
    std::string bytes{};
    unsigned held{};
    int bits{};
    for (const auto ch : text) {
        const auto digit = digits.find(ch);
        if (digit == std::string_view::npos) {
            return {};
        }
        held = (held << 6U | static_cast<unsigned>(digit)) & 0xFFFFU;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes += static_cast<char>(held >> static_cast<unsigned>(bits) & 0xFFU);
        }
    }
    return bytes;
}

auto kept_name(std::string_view name) noexcept -> std::string {
    std::string kept{};
    for (const auto ch : name) {
        std::string_view spelled{&ch, 1};
        for (const auto& [plain, other] : kSpelled) {
            if (spelled == plain) {
                spelled = other;
                break;
            }
        }
        kept += spelled;
    }
    return kept;
}

auto real_name(std::string_view kept) noexcept -> std::string {
    std::string name{};
    while (!kept.empty()) {
        auto taken = kept.substr(0, 1);
        auto plain = taken;
        for (const auto& [own, other] : kSpelled) {
            if (kept.starts_with(other)) {
                taken = other;
                plain = own;
                break;
            }
        }
        name += plain;
        kept.remove_prefix(taken.size());
    }
    return name;
}

auto missing_from(const std::string& directory, const std::vector<Download>& downloads) noexcept -> std::vector<Download> {
    std::vector<Download> missing{};
    std::set<std::string_view> seen{};
    for (const auto& download : downloads) {
        if (!seen.insert(download.name).second) {
            continue;
        }
        std::error_code failed{};
        const auto size = fs::file_size(fmt::format("{}/{}", directory, kept_name(download.name)), failed);
        if (failed || size == 0 || (download.size != 0 && size != download.size)) {
            missing.push_back(download);
        }
    }
    std::ranges::sort(missing, [](const Download& a, const Download& b) { return a.size != b.size ? a.size > b.size : a.name < b.name; });
    return missing;
}

auto bytes_of(const std::vector<Download>& downloads) noexcept -> std::uint64_t {
    std::uint64_t bytes{};
    for (const auto& download : downloads) {
        bytes += download.size;
    }
    return bytes;
}

auto fetch(const std::vector<Download>& downloads, const std::string& directory, const std::string& state) noexcept
    -> std::expected<void, std::string> {
    const auto wanted = missing_from(directory, downloads);
    if (wanted.empty()) {
        return {};
    }
    std::error_code failed{};
    fs::create_directories(directory, failed);
    // a file of the right name and the wrong size would stand in the way of the right one
    for (const auto& download : wanted) {
        fs::remove(fmt::format("{}/{}", directory, kept_name(download.name)), failed);
    }
    const auto wrong = [] { return std::unexpected(fmt::format("could not start the download: {}", aria2l_last_error())); };
    const Session session{{{"dir", directory.c_str()}, {"state-dir", state.c_str()}, {"incomplete-suffix", ".part"},
        {"auto-file-renaming", "false"}, {"max-concurrent-downloads", "16"}, {"split", "4"}, {"max-connection-per-server", "4"},
        {"min-split-size", "8M"}, {"connect-timeout", "10"}, {"timeout", "20"}}};
    if (session.get() == nullptr) {
        return wrong();
    }
    std::vector<std::uint64_t> ids{};
    for (const auto& download : wanted) {
        ids.push_back(add(session, download));
        if (ids.back() == 0) {
            return wrong();
        }
    }

    const auto total = bytes_of(wanted);
    std::uint64_t tenth{};
    for (int left = 1; left == 1;) {
        left = aria2l_run(session.get(), ARIA2L_RUN_ONCE);
        if (interrupted() != 0) {
            return std::unexpected("the download was stopped"s);
        }
        if (left < 0) {
            return std::unexpected(fmt::format("the download failed: {}", aria2l_last_error()));
        }
        std::uint64_t now{};
        for (const auto id : ids) {
            aria2l_info info{};
            if (aria2l_download(session.get(), id, &info) == 0) {
                now += info.completed_length;
            }
        }
        if (total != 0 && now * 10 / total > tenth && now < total) {
            tenth = now * 10 / total;
            msg2(fmt::format("{} of {} MiB", now >> 20U, total >> 20U));
        }
    }

    constexpr std::size_t kNamed = 5;
    std::size_t count{};
    std::string names{};
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        aria2l_info info{};
        const bool known = aria2l_download(session.get(), ids[i], &info) == 0;
        if (known && info.status == ARIA2L_COMPLETE) {
            continue;
        }
        if (++count <= kNamed) {
            names += fmt::format("{}\"{}\" ({})", names.empty() ? "" : ", ", wanted[i].name, known ? info.error_message : aria2l_last_error());
        }
    }
    if (count == 0) {
        return {};
    }
    return std::unexpected(fmt::format("{} of {} files could not be downloaded: {}{}", count, wanted.size(), names, count > kNamed ? ", ..." : ""));
}

}  // namespace headless
