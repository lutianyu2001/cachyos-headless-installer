// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/download_directory.hpp"
#include "headless/files.hpp"

#include <unistd.h>  // for getpid

#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using headless::DownloadDirectory;
using headless::write_file;

namespace {

struct Place {
    fs::path path{fs::temp_directory_path() / ("cachyos-download-directory-" + std::to_string(::getpid()))};
    Place() { fs::create_directories(path); }
    ~Place() { fs::remove_all(path); }
    Place(const Place&)                    = delete;
    Place(Place&&)                         = delete;
    auto operator=(const Place&) -> Place& = delete;
    auto operator=(Place&&) -> Place&      = delete;
};

}  // namespace

TEST_CASE("download directory test") {
    const Place place{};

    SECTION("one made by this run goes as a whole") {
        const auto path      = (place.path / "a" / "downloads").string();
        const auto directory = DownloadDirectory::open(path);
        REQUIRE(directory);
        CHECK_EQ(directory->path(), fs::canonical(path).string());
        CHECK(directory->finished_on().empty());
        fs::create_directories(path + "/packages");
        REQUIRE(write_file(path + "/packages/one", "12345"));
        CHECK_EQ(directory->size(), 5);
        directory->discard();
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("what was there before stays") {
        const auto path = (place.path / "downloads").string();
        fs::create_directories(path + "/packages");
        fs::create_directories(path + "/index");
        REQUIRE(write_file(path + "/packages/old", "old"));
        REQUIRE(write_file(path + "/index/servers.tsv", "core\tx\n"));
        const auto directory = DownloadDirectory::open(path);
        REQUIRE(directory);
        // 2026-12-31
        CHECK_EQ(directory->finished_on().size(), 10);
        REQUIRE(write_file(path + "/packages/new", "new"));
        fs::create_directories(path + "/index.new/deeper");
        REQUIRE(write_file(path + "/index.new/deeper/file", "new"));
        // a link is taken away, and not what it leads to
        fs::create_symlink(path + "/packages/old", path + "/link");
        // a new file in an older one's place came with this run
        REQUIRE(write_file(path + "/replacement", "new"));
        fs::rename(path + "/replacement", path + "/index/servers.tsv");
        directory->discard();
        CHECK(fs::exists(path + "/packages/old"));
        CHECK_FALSE(fs::exists(path + "/index/servers.tsv"));
        CHECK_FALSE(fs::exists(path + "/packages/new"));
        CHECK_FALSE(fs::exists(path + "/index.new"));
        CHECK_FALSE(fs::is_symlink(path + "/link"));
    }
    SECTION("a file is in its place") {
        const auto path = (place.path / "file").string();
        REQUIRE(write_file(path, ""));
        CHECK_FALSE(DownloadDirectory::open(path));
    }
}
