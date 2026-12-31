// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The files an install needs, all downloaded before the root partition is formatted. The library aria2l downloads
// them: this is what it is given, and how the files are kept in the download directory.

#include <cstdint>  // for uint64_t

#include <expected>     // for expected
#include <functional>   // for function
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace headless {

struct Download {
    // the file's name as its server spells it
    std::string name{};
    // 0 and empty where they are not known: for a signature that is a file of its own, and the size also for a package
    // whose file lies in pacman's cache, whole or not, since `pacman` prints what is left to download
    std::uint64_t size{};
    std::string sha256{};
    // a package's signature in base64, where the repository's database holds it
    std::string signature{};
    // the directories that hold the file, one on each server, the best server first
    std::vector<std::string> servers{};
};

/// The bytes that `text` stands for in base64; empty when it is not base64.
[[nodiscard]] auto from_base64(std::string_view text) noexcept -> std::string;

/// What `pacman -Sp` is asked to print for each package, so that `listed_packages` can read it.
inline constexpr std::string_view kPackageFormat{"%r\t%f\t%s\t%h\t%g"};

/// The packages in what `pacman -Sp` printed in that format, each followed by its signature where the repository's
/// database does not hold it. `servers_of` gives the servers of a repository. A line
/// of another form is an error: a package left out here would be missed only once the disk is formatted.
[[nodiscard]] auto listed_packages(std::string_view printed,
    const std::function<std::vector<std::string>(const std::string&)>& servers_of) noexcept
    -> std::expected<std::vector<Download>, std::string>;

/// The name a file is kept under. A package's version may hold a colon, which the file systems of many USB drives
/// (FAT, exFAT, NTFS) do not allow in a name.
[[nodiscard]] auto kept_name(std::string_view name) noexcept -> std::string;
/// The file's own name again.
[[nodiscard]] auto real_name(std::string_view kept) noexcept -> std::string;

/// Those of the files that are not in `directory` whole, each once, the largest first: a large one started last
/// would be waited for alone. What is there is told by its size: checksums are the business of `pacman`, which
/// checks every package again before it installs it.
[[nodiscard]] auto missing_from(const std::string& directory, const std::vector<Download>& downloads) noexcept -> std::vector<Download>;

/// How many bytes the files take together.
[[nodiscard]] auto bytes_of(const std::vector<Download>& downloads) noexcept -> std::uint64_t;

/// Downloads into `directory` those of the files that are not there whole; how far each file is, is kept in the
/// directory `state`. A file has its own name only once it is whole and its checksum was right, so a download that
/// was stopped goes on where it was when this is called again. It says how far it is.
[[nodiscard]] auto fetch(const std::vector<Download>& downloads, const std::string& directory, const std::string& state) noexcept
    -> std::expected<void, std::string>;

}  // namespace headless
