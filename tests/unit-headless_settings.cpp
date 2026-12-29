// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/files.hpp"
#include "headless/settings.hpp"

#include <unistd.h>  // for close, mkstemp, unlink

#include <string>
#include <string_view>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace {

// a settings file with this content, removed when it goes
class File final {
 public:
    explicit File(std::string_view content) {
        const int fd = ::mkstemp(m_path.data());
        REQUIRE(fd >= 0);
        ::close(fd);
        REQUIRE(headless::write_file(m_path, content));
    }
    ~File() { ::unlink(m_path.c_str()); }
    File(const File&)                    = delete;
    auto operator=(const File&) -> File& = delete;

    [[nodiscard]] auto path() const -> const std::string& { return m_path; }

 private:
    std::string m_path{"/tmp/unit-headless-settings.XXXXXX"};
};

constexpr auto kSmallest = R"(
root = "PARTUUID=0a1b2c3d-0001-4000-8000-000000000001"
esp = "/dev/vda1"
host_name = "example"
user_name = "sky"
)"sv;

auto checked(std::string_view more) -> std::string {
    const File file{std::string{kSmallest} + std::string{more}};
    const auto settings = headless::load_settings(file.path());
    REQUIRE(settings.has_value());
    const auto result = headless::check_settings(*settings);
    return result ? std::string{} : result.error();
}

}  // namespace

TEST_CASE("a settings file is read")
{
    SECTION("the smallest one, with the defaults for the rest")
    {
        const File file{kSmallest};
        const auto settings = headless::load_settings(file.path());
        REQUIRE(settings.has_value());
        CHECK(settings->root == "PARTUUID=0a1b2c3d-0001-4000-8000-000000000001");
        CHECK(settings->esp == "/dev/vda1");
        CHECK(settings->desktop == "kde");
        CHECK(settings->boot_loader == "grub");
        CHECK(settings->root_file_system == "btrfs");
        CHECK(settings->kernels == std::vector{"linux-cachyos"s});
        CHECK_FALSE(settings->encrypt_root);
        CHECK(settings->directory == "/tmp");
        CHECK(headless::check_settings(*settings).has_value());
    }
    SECTION("every kind of value")
    {
        const File file{std::string{kSmallest} + R"(
autologin = true
kernels = ["linux-cachyos-lts", "linux-cachyos"]
additional_packages = []
ssh_host_keys = """
keys/host-keys
"""
)"};
        const auto settings = headless::load_settings(file.path());
        REQUIRE(settings.has_value());
        CHECK(settings->autologin);
        CHECK(settings->kernels == std::vector{"linux-cachyos-lts"s, "linux-cachyos"s});
        CHECK(settings->additional_packages.empty());
        CHECK(settings->ssh_host_keys == "keys/host-keys\n");
    }
    SECTION("a name that is no setting")
    {
        const File file{"rooot = \"/dev/vda2\"\n"};
        const auto settings = headless::load_settings(file.path());
        REQUIRE_FALSE(settings.has_value());
        CHECK(settings.error().contains("no setting is named `rooot`"));
        CHECK(settings.error().contains("line 1"));
    }
    SECTION("a value of the wrong kind")
    {
        for (const auto line : {"autologin = \"yes\""sv, "kernels = \"linux-cachyos\""sv, "host_name = 3"sv, "kernels = [1]"sv}) {
            const File file{line};
            const auto settings = headless::load_settings(file.path());
            REQUIRE_FALSE(settings.has_value());
            CHECK(settings.error().contains(" takes "));
        }
    }
    SECTION("a file that is not TOML, and one that is not there")
    {
        const File file{"root = \n"};
        CHECK_FALSE(headless::load_settings(file.path()).has_value());
        CHECK_FALSE(headless::load_settings("/nonexistent/settings.toml").has_value());
    }
}

TEST_CASE("settings are checked")
{
    SECTION("what a file must hold")
    {
        const File file{"esp = \"/dev/vda1\"\n"};
        const auto settings = headless::load_settings(file.path());
        REQUIRE(settings.has_value());
        const auto missing = headless::missing_settings(*settings);
        CHECK(missing == std::vector{"root"sv, "host_name"sv, "user_name"sv});
        CHECK_FALSE(headless::check_settings(*settings).has_value());
    }
    SECTION("single values")
    {
        CHECK(headless::check_setting("root", "/dev/nvme0n1p5").empty());
        CHECK(headless::check_setting("root", "PARTUUID=abc").empty());
        CHECK_FALSE(headless::check_setting("root", "nvme0n1p5").empty());
        CHECK_FALSE(headless::check_setting("esp", "PARTUUID=").empty());
        CHECK(headless::check_setting("user_name", "_sky-2").empty());
        CHECK_FALSE(headless::check_setting("user_name", "root").empty());
        CHECK_FALSE(headless::check_setting("user_name", "Sky").empty());
        CHECK_FALSE(headless::check_setting("user_name", "2sky").empty());
        CHECK(headless::check_setting("host_name", "Example-PC").empty());
        CHECK_FALSE(headless::check_setting("host_name", "-pc").empty());
        CHECK_FALSE(headless::check_setting("host_name", "my pc").empty());
    }
    SECTION("values that are refused")
    {
        CHECK(checked("").empty());
        CHECK(checked("desktop = \"plasma\"").contains("`desktop`"));
        CHECK(checked("boot_loader = \"lilo\"").contains("`boot_loader`"));
        CHECK(checked("root_file_system = \"ntfs\"").contains("`root_file_system`"));
        CHECK(checked("user_shell = \"/bin/sh\"").contains("`user_shell`"));
        CHECK(checked("boot_entry = \"second\"").contains("`boot_entry`"));
        CHECK(checked("full_name = \"Sky, the user\"").contains("`full_name`"));
        CHECK(checked("keymap = \"us intl\"").contains("`keymap`"));
        CHECK(checked("kernels = []").contains("`kernels`"));
        CHECK(checked("root_uuid = \"1234\"").contains("`root_uuid`"));
    }
    SECTION("values that do not go together")
    {
        CHECK(checked("autologin = true\ndesktop = \"none\"").contains("`autologin`"));
        CHECK(checked("autologin = true\ndesktop = \"cosmic\"").contains("`autologin`"));
        CHECK(checked("root_file_system = \"zfs\"\nencrypt_root = true").contains("GRUB"));
        CHECK(checked("root_file_system = \"zfs\"\nboot_loader = \"limine\"\nencrypt_root = true").empty());
        CHECK(checked("root_file_system = \"zfs\"\nroot_uuid = \"0a1b2c3d-0001-4000-8000-000000000001\"").contains("`root_uuid`"));
        CHECK(checked("root_file_system = \"zfs\"\nboot_loader = \"limine\"\nencrypt_root = true\nencryption_passphrase = \"short\"")
                  .contains("at least 8"));
        CHECK(checked("encrypt_root = true\nencryption_passphrase = \"short\"").empty());
    }
    SECTION("the form of a UUID")
    {
        CHECK(headless::is_uuid("0a1b2c3d-0001-4000-8000-000000000001"));
        CHECK_FALSE(headless::is_uuid("0A1B2C3D-0001-4000-8000-000000000001"));
        CHECK_FALSE(headless::is_uuid("0a1b2c3d000140008000000000000001"));
        CHECK_FALSE(headless::is_uuid(""));
    }
}
