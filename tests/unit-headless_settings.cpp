// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest_compatibility.h"

#include "headless/files.hpp"
#include "headless/settings.hpp"

#include <stdlib.h>  // for mkdtemp
#include <unistd.h>  // for close, mkstemp, unlink

#include <filesystem>
#include <string>
#include <string_view>

#include <fmt/format.h>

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

// a directory of settings files, removed with them when it goes
class Directory final {
 public:
    Directory() { REQUIRE(::mkdtemp(m_path.data()) != nullptr); }
    ~Directory() {
        std::error_code failed{};
        std::filesystem::remove_all(m_path, failed);
    }
    Directory(const Directory&)                    = delete;
    auto operator=(const Directory&) -> Directory& = delete;

    /// Writes the file `name` there, making the directories on the way to it, and gives its path.
    auto file(std::string_view name, std::string_view content) const -> std::string {
        const auto path = std::filesystem::path{m_path} / name;
        std::filesystem::create_directories(path.parent_path());
        REQUIRE(headless::write_file(path.string(), content));
        return path.string();
    }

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
        CHECK(settings->desktops == std::vector{"kde"s});
        CHECK(settings->boot_loader == "grub");
        CHECK(settings->root_file_system == "btrfs");
        CHECK(settings->kernels == std::vector{"linux-cachyos"s});
        CHECK_FALSE(settings->encrypt_root);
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
        CHECK(settings.error().contains("no setting is named \"rooot\""));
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
    SECTION("kernel crash logs")
    {
        const auto command_line = [](std::string_view lines) {
            const File file{lines};
            const auto settings = headless::load_settings(file.path());
            REQUIRE(settings.has_value());
            return headless::kernel_command_line(*settings);
        };
        CHECK(command_line("").empty());
        CHECK(command_line("kernel_parameters = \"quiet\"") == "quiet");
        CHECK(command_line("save_kernel_crash_logs = true") == "efi_pstore.pstore_disable=0");
        CHECK(command_line("save_kernel_crash_logs = true\nkernel_parameters = \"a=1 b\"") == "a=1 b efi_pstore.pstore_disable=0");
    }
    SECTION("the firewall")
    {
        const File file{std::string{kSmallest} + R"(
firewall = "firewalld"
firewall_incoming = "allow"
firewall_allow = [
  "22/tcp",
  { name = "web", description = "A server", ports = ["80/tcp", "443/tcp"], from = "10.0.0.0/8", to = ["10.0.0.1"], limit = "10/m" },
  { protocols = "esp", limit = false },
]
firewall_deny = [{ ports = "445/tcp", reject = true }]
)"};
        const auto settings = headless::load_settings(file.path());
        REQUIRE(settings.has_value());
        const auto& firewall = settings->firewall;
        CHECK(firewall.program == "firewalld");
        CHECK(firewall.incoming == "allow");
        REQUIRE(firewall.allow.size() == 3);
        CHECK(firewall.allow[0] == headless::FirewallRule{.ports = {"22/tcp"}});
        CHECK(firewall.allow[1] == headless::FirewallRule{.name = "web", .description = "A server", .ports = {"80/tcp", "443/tcp"},
                  .from = {"10.0.0.0/8"}, .to = {"10.0.0.1"}, .limited = true, .rate = "10/m"});
        CHECK(firewall.allow[2] == headless::FirewallRule{.protocols = {"esp"}});
        CHECK(firewall.deny == std::vector{headless::FirewallRule{.ports = {"445/tcp"}, .reject = true}});
        CHECK(headless::check_settings(*settings).has_value());
    }
    SECTION("rules of the firewall that are none")
    {
        const auto refused = [](std::string_view line) {
            const File file{line};
            const auto settings = headless::load_settings(file.path());
            REQUIRE_FALSE(settings.has_value());
            CHECK(settings.error().contains("line 1: `firewall"));
            return settings.error();
        };
        CHECK(refused("firewall = true").contains(" takes "));
        CHECK(refused("firewall_allow = \"22/tcp\"").contains(" takes a list"));
        CHECK(refused("firewall_allow = [22]").contains(" takes a list"));
        CHECK(refused("firewall_deny = [{ port = \"22/tcp\" }]").contains("a rule has no \"port\""));
        CHECK(refused("firewall_deny = [{ ports = [] }]").contains("`ports` takes"));
        CHECK(refused("firewall_deny = [{ from = 3 }]").contains("`from` takes"));
        CHECK(refused("firewall_deny = [{ name = \"\" }]").contains("`name` takes"));
        CHECK(refused("firewall_deny = [{ reject = \"yes\" }]").contains("`reject` takes"));
        CHECK(refused("firewall_allow = [{ limit = 6 }]").contains("`limit` takes"));
    }
    SECTION("a file that is not TOML, and one that is not there")
    {
        const File file{"root = \n"};
        CHECK_FALSE(headless::load_settings(file.path()).has_value());
        CHECK_FALSE(headless::load_settings("/nonexistent/settings.toml").has_value());
    }
}

TEST_CASE("`desktop` names one desktop or several")
{
    const auto desktops = [](const std::string& value) {
        const File file{std::string{kSmallest} + "desktop = " + value + "\n"};
        const auto settings = headless::load_settings(file.path());
        return settings ? settings->desktops : std::vector{settings.error()};
    };
    CHECK(desktops("\"xfce\"") == std::vector{"xfce"s});
    CHECK(desktops("[\"kde\", \"xfce\"]") == std::vector{"kde"s, "xfce"s});
    CHECK(desktops("true").front().contains("`desktop` takes a string in quotes, or a list of them"));
    CHECK(desktops("[1]").front().contains("`desktop` takes a string in quotes, or a list of them"));
}

TEST_CASE("`ssh_ports` names the ports of each SSH server")
{
    using Servers = std::vector<std::vector<int>>;
    const auto read = [](std::string_view line) {
        const File file{std::string{kSmallest} + "\n" + std::string{line} + "\n"};
        return headless::load_settings(file.path());
    };
    CHECK(headless::ssh_ports_of(*read("")).empty());
    CHECK(headless::ssh_ports_of(*read("ssh_ports = []")).empty());
    CHECK(headless::ssh_ports_of(*read("ssh_authorized_keys = \"key.pub\"")) == Servers{{22}});
    CHECK(headless::ssh_ports_of(*read("ssh_ports = 120")) == Servers{{120}});
    CHECK(headless::ssh_ports_of(*read("ssh_ports = [22, 120]")) == Servers{{22}, {120}});
    CHECK(headless::ssh_ports_of(*read("ssh_ports = [[22, 2222], 120]")) == Servers{{22, 2222}, {120}});
    CHECK(headless::ssh_ports_of(*read("ssh_ports = [120, [22, 2222]]")) == Servers{{120}, {22, 2222}});
    for (const auto line : {"ssh_ports = 0"sv, "ssh_ports = 65536"sv, "ssh_ports = [\"22\"]"sv, "ssh_ports = 22.5"sv, "ssh_ports = true"sv,
             "ssh_ports = [[]]"sv, "ssh_ports = [22, [120, [2222]]]"sv}) {
        const auto settings = read(line);
        REQUIRE_FALSE(settings.has_value());
        CHECK(settings.error().contains("`ssh_ports` takes a port"));
    }
    for (const auto line : {"ssh_ports = [22, 22]"sv, "ssh_ports = [[22, 2222], 22]"sv}) {
        const auto settings = read(line);
        REQUIRE_FALSE(settings.has_value());
        CHECK(settings.error().contains("port 22 is named twice"));
    }
}
TEST_CASE("the largest size of the system log")
{
    const auto problem = [](std::string_view value) { return checked(fmt::format("system_log_max_size = \"{}\"\n", value)); };
    for (const auto* size : {"", "8G", "500M", "999999M"}) {
        CHECK(problem(size).empty());
    }
    for (const auto* size : {"8", "G", "0G", "08G", "8 G", "8GB", "8GiB", "8g", "-8G", "1.5G", "9999999M", "8G\\nStorage=none"}) {
        CHECK(problem(size).contains("`system_log_max_size`"));
    }
}

TEST_CASE("the keyring is KDE's to choose")
{
    for (const auto* lines : {"keyring = \"\"\n", "keyring = \"gnome-keyring\"\n", "keyring = \"gnome-keyring\"\ndesktop = [\"xfce\", \"kde\"]\n",
             "keyring = \"gnome-keyring\"\nexcluded_packages = [\"kwallet-pam\"]\n", "keyring = \"oo7\"\n"}) {
        CHECK(checked(lines).empty());
    }
    for (const auto* lines : {"keyring = \"kwallet\"\n", "keyring = \"gnome-keyring\"\ndesktop = \"xfce\"\n", "keyring = \"gnome-keyring\"\ndesktop = \"none\"\n",
             "keyring = \"oo7\"\ndesktop = \"gnome\"\n", "keyring = \"oo7\"\ndesktop = [\"kde\", \"xfce\"]\n"}) {
        CHECK(checked(lines).contains("`keyring`"));
    }
    CHECK(checked("keyring = \"gnome-keyring\"\nexcluded_packages = [\"gnome-keyring\"]\n").contains("`excluded_packages`"));
    CHECK(checked("keyring = \"oo7\"\nexcluded_packages = [\"oo7\"]\n").contains("`excluded_packages`"));
    CHECK(checked("keyring = \"oo7\"\nadditional_packages = [\"gnome-keyring\"]\n").contains("`additional_packages`"));
}

TEST_CASE("scripts are read")
{
    const Directory directory{};
    const auto problem = [&](std::string_view text) {
        const auto settings = headless::load_settings(directory.file("wrong.toml", text));
        return settings ? ""s : settings.error();
    };

    SECTION("in their order, each file named from where the settings file is")
    {
        directory.file("shared/common.toml", "[[scripts]]\nwhen = \"end\"\nrun = \"a.sh\"\n\n[[scripts]]\nwhen = \"download\"\nrun = \"../b.sh\"\n");
        const auto settings = headless::load_settings(directory.file("pc.toml", "extends = \"shared/common.toml\"\n"));
        REQUIRE(settings.has_value());
        REQUIRE(settings->scripts.size() == 2);
        CHECK(settings->scripts[0].when == "end");
        CHECK(settings->scripts[0].run.ends_with("/shared/a.sh"));
        CHECK(settings->scripts[1].when == "download");
        CHECK(settings->scripts[1].run.ends_with("/b.sh"));
        CHECK_FALSE(settings->scripts[1].run.contains(".."));
    }
    SECTION("a file's own replace those of the file it extends")
    {
        directory.file("common.toml", "[[scripts]]\nwhen = \"end\"\nrun = \"a.sh\"\n");
        const auto settings = headless::load_settings(directory.file("pc.toml", "extends = \"common.toml\"\nscripts = []\n"));
        REQUIRE(settings.has_value());
        CHECK(settings->scripts.empty());
    }
    SECTION("what is wrong with one is said")
    {
        CHECK(problem("scripts = \"a.sh\"\n").contains("line 1: each entry of `scripts` is written under `[[scripts]]`"));
        CHECK(problem("scripts = [\"a.sh\"]\n").contains("each entry of `scripts` is written under `[[scripts]]`"));
        CHECK(problem("[[scripts]]\nwhen = \"later\"\nrun = \"a.sh\"\n").contains("`when` of a script: `download`, `packages` or `end`"));
        CHECK(problem("[[scripts]]\nrun = \"a.sh\"\n").contains("`when` of a script"));
        CHECK(problem("[[scripts]]\nwhen = \"end\"\n").contains("a script has no `run`"));
        CHECK(problem("[[scripts]]\nwhen = \"end\"\nrun = true\n").contains("line 3: `run` takes a string in quotes"));
        // a setting written after it belongs to it in TOML
        CHECK(problem("[[scripts]]\nwhen = \"end\"\nrun = \"a.sh\"\ndesktop = \"kde\"\n").contains("line 4: an entry of `scripts` has `when` or `run`, not \"desktop\"; other settings go above"));
    }
}

TEST_CASE("a settings file extends others")
{
    const Directory directory{};

    SECTION("its own values replace those of the file it extends")
    {
        directory.file("common.toml", "desktop = \"gnome\"\nkeymap = \"de\"\nkernels = [\"linux-cachyos\", \"linux-cachyos-lts\"]\n");
        const auto given = directory.file("pc.toml", "extends = \"common.toml\"\nkeymap = \"fr\"\nkernels = [\"linux-cachyos-bore\"]\n");
        const auto settings = headless::load_settings(given);
        REQUIRE(settings.has_value());
        CHECK(settings->desktops == std::vector{"gnome"s});
        CHECK(settings->keymap == "fr");
        // a list is replaced whole
        CHECK(settings->kernels == std::vector{"linux-cachyos-bore"s});
        // what neither sets keeps its default
        CHECK(settings->boot_loader == "grub");
        REQUIRE(settings->files.size() == 2);
        CHECK(settings->files.front() == given);
        CHECK(settings->files.back().ends_with("/common.toml"));
    }
    SECTION("a file is named from where the file that extends it is")
    {
        directory.file("shared/common.toml", "extends = \"../locale/german.toml\"\ndesktop = \"xfce\"\n");
        directory.file("locale/german.toml", "keymap = \"de\"\nlocale = \"de_DE.UTF-8\"\n");
        const auto settings = headless::load_settings(directory.file("devices/pc.toml", "extends = \"../shared/common.toml\"\n"));
        REQUIRE(settings.has_value());
        CHECK(settings->desktops == std::vector{"xfce"s});
        CHECK(settings->locale == "de_DE.UTF-8");
        CHECK(settings->files.size() == 3);
    }
    SECTION("of several files, one listed earlier comes before one listed later")
    {
        directory.file("laptop.toml", "extends = \"common.toml\"\nhost_name = \"laptop\"\ndesktop = \"kde\"\n");
        directory.file("server.toml", "extends = \"common.toml\"\nhost_name = \"server\"\ndesktop = \"none\"\nuser_shell = \"/usr/bin/zsh\"\n");
        // what both extend comes after both, though laptop.toml names it first
        directory.file("common.toml", "host_name = \"common\"\nuser_shell = \"/usr/bin/fish\"\ntimezone = \"Europe/Berlin\"\n");
        const auto settings = headless::load_settings(directory.file("both.toml", "extends = [\"laptop.toml\", \"server.toml\"]\n"));
        REQUIRE(settings.has_value());
        CHECK(settings->host_name == "laptop");
        CHECK(settings->desktops == std::vector{"kde"s});
        CHECK(settings->user_shell == "/usr/bin/zsh");
        CHECK(settings->timezone == "Europe/Berlin");
        REQUIRE(settings->files.size() == 4);
        CHECK(settings->files[1].ends_with("/laptop.toml"));
        CHECK(settings->files[2].ends_with("/server.toml"));
        CHECK(settings->files[3].ends_with("/common.toml"));
    }
    SECTION("files that `ssh_host_keys` names are looked up from the file that sets it")
    {
        directory.file("shared/common.toml", "ssh_host_keys = \"keys\"\n");
        const auto extending = headless::load_settings(directory.file("pc.toml", "extends = \"shared/common.toml\"\n"));
        REQUIRE(extending.has_value());
        CHECK(extending->ssh_host_keys_directory.ends_with("/shared"));
        const auto replacing = headless::load_settings(directory.file("other/pc.toml", "extends = \"../shared/common.toml\"\nssh_host_keys = \"mine\"\n"));
        REQUIRE(replacing.has_value());
        CHECK(replacing->ssh_host_keys_directory.ends_with("/other"));
    }
    SECTION("a file that extends nothing is the only one read")
    {
        const auto given    = directory.file("alone.toml", kSmallest);
        const auto settings = headless::load_settings(given);
        REQUIRE(settings.has_value());
        CHECK(settings->files == std::vector{given});
    }
    SECTION("what is refused")
    {
        const auto refused = [&](std::string_view content) {
            const auto settings = headless::load_settings(directory.file("given.toml", content));
            REQUIRE_FALSE(settings.has_value());
            return settings.error();
        };
        CHECK(refused("extends = \"missing.toml\"\n").contains("is not there"));
        CHECK(refused("extends = \"\"\n").contains("is not there"));
        CHECK(refused("extends = 3\n").contains("`extends` takes"));
        CHECK(refused("extends = [\"given.toml\", 3]\n").contains("`extends` takes"));
        // a file that extends itself, at once or through another
        CHECK(refused("extends = \"given.toml\"\n").contains("in turn extends this file"));
        directory.file("back.toml", "extends = \"given.toml\"\n");
        CHECK(refused("extends = \"back.toml\"\n").contains("in turn extends this file"));
        // a mistake in an extended file is reported with that file's name
        directory.file("wrong.toml", "dekstop = \"kde\"\n");
        CHECK(refused("extends = \"wrong.toml\"\n").contains("wrong.toml\", line 1: no setting is named \"dekstop\""));
        // first.toml before second.toml as listed, and after it since second.toml extends it
        directory.file("first.toml", "desktop = \"kde\"\n");
        directory.file("second.toml", "extends = \"first.toml\"\n");
        CHECK(refused("extends = [\"first.toml\", \"second.toml\"]\n").contains("cannot be put in one order"));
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
        CHECK(checked("desktop = [\"kde\", \"plasma\"]").contains("`desktop`"));
        CHECK(checked("desktop = []").contains("`desktop`"));
        CHECK(checked("desktop = [\"kde\", \"kde\"]").contains("[\"kde\", \"xfce\"], [\"xfce\", \"kde\"]"));
        CHECK(checked("desktop = [\"kde\", \"none\"]").contains("together there are"));
        CHECK(checked("desktop = [\"kde\", \"xfce\"]").empty());
        CHECK(checked("boot_loader = \"lilo\"").contains("`boot_loader`"));
        CHECK(checked("root_file_system = \"ntfs\"").contains("`root_file_system`"));
        CHECK(checked("user_shell = \"/bin/sh\"").contains("`user_shell`"));
        CHECK(checked("boot_entry = \"second\"").contains("`boot_entry`"));
        CHECK(checked("full_name = \"Sky, the user\"").contains("`full_name`"));
        CHECK(checked("keymap = \"us intl\"").contains("`keymap`"));
        CHECK(checked("kernels = []").contains("`kernels`"));
        CHECK(checked("root_uuid = \"1234\"").contains("`root_uuid`"));
        CHECK(checked("firewall_allow = [\"22\"]").contains("`firewall_allow`"));
        CHECK(checked("excluded_packages = [\"ufw\"]").contains("`excluded_packages`"));
        CHECK(checked("additional_packages = [\"firewalld\"]").contains("`firewall`"));
    }
    SECTION("values that do not go together")
    {
        CHECK(checked("autologin = true\ndesktop = \"none\"").contains("`autologin`"));
        CHECK(checked("autologin = true\ndesktop = \"cosmic\"").contains("`autologin`"));
        // the first desktop brings the login screen
        CHECK(checked("autologin = true\ndesktop = [\"cosmic\", \"kde\"]").contains("`autologin`"));
        CHECK(checked("autologin = true\ndesktop = [\"kde\", \"cosmic\"]").empty());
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

TEST_CASE("lists of tables are read")
{
    SECTION("partitions to format and subvolumes")
    {
        const File file{std::string{kSmallest} + R"(
btrfs_subvolumes = [{ name = "@", mount = "/" }, { name = "@home", mount = "/home" }]
[[partitions_to_format]]
partition = "/dev/vda3"
file_system = "ext4"
mount = "/srv"
label = "data"
mount_options = "noatime"
[[partitions_to_format]]
partition = "/dev/vda4"
file_system = "encrypted-swap"
)"};
        const auto settings = headless::load_settings(file.path());
        REQUIRE(settings.has_value());
        CHECK(headless::check_settings(*settings).has_value());
        REQUIRE(settings->partitions_to_format.size() == 2);
        const auto& first = settings->partitions_to_format[0];
        CHECK(first.partition == "/dev/vda3");
        CHECK(first.file_system == "ext4");
        CHECK(first.mount == "/srv");
        CHECK(first.label == "data");
        CHECK(first.mount_options == "noatime");
        CHECK_FALSE(first.is_swap());
        CHECK(settings->partitions_to_format[1].is_swap());
        REQUIRE(settings->btrfs_subvolumes.size() == 2);
        CHECK(settings->btrfs_subvolumes[1].name == "@home");
        CHECK(settings->btrfs_subvolumes[1].mount == "/home");
    }
    SECTION("an unknown key, or a value of another kind")
    {
        for (const auto entry : {"[[partitions_to_format]]\nmuont = \"/srv\"\n"sv, "[[partitions_to_format]]\nmount = 3\n"sv,
                 "partitions_to_format = \"/dev/vda3\"\n"sv, "btrfs_subvolumes = [\"@\"]\n"sv}) {
            const File file{std::string{kSmallest} + std::string{entry}};
            CHECK_FALSE(headless::load_settings(file.path()).has_value());
        }
    }
}

TEST_CASE("partitions to format are checked")
{
    const auto entry = [](std::string_view rest) { return checked(fmt::format("[[partitions_to_format]]\npartition = \"/dev/vda3\"\n{}\n", rest)); };
    CHECK(entry("file_system = \"xfs\"\nmount = \"/home\"").empty());
    CHECK(entry("file_system = \"swap\"\nlabel = \"swap\"").empty());
    CHECK(entry("file_system = \"ntfs\"\nmount = \"/home\"").contains("`file_system` is"));
    CHECK(entry("file_system = \"xfs\"").contains("is missing"));
    CHECK(entry("file_system = \"swap\"\nmount = \"/home\"").contains("swap has no `mount`"));
    CHECK(entry("file_system = \"encrypted-swap\"\nlabel = \"swap\"").contains("no `label`"));
    CHECK(entry("file_system = \"xfs\"\nmount = \"/home\"\nlabel = \"longer-than-12\"").contains("at most 12"));
    CHECK(entry("file_system = \"xfs\"\nmount = \"/home\"\nmount_options = \"noatime, nodev\"").contains("`mount_options`"));
    for (const auto mount : {"/"sv, "/boot"sv, "/boot/efi"sv, "/usr"sv, "/etc/x"sv, "home"sv, "/home/"sv, "/a/../etc"sv}) {
        CHECK_FALSE(entry(fmt::format("file_system = \"xfs\"\nmount = \"{}\"", mount)).empty());
    }
    // the root partition, and a directory `fstab` mounts already
    CHECK(checked("[[partitions_to_format]]\npartition = \"/dev/vda1\"\nfile_system = \"swap\"\n").contains("a second time"));
    CHECK(checked("fstab = \"UUID=1 /home ext4 defaults 0 2\"\n[[partitions_to_format]]\npartition = \"/dev/vda3\"\nfile_system = \"xfs\"\nmount = \"/home\"\n")
              .contains("already"));
}

TEST_CASE("the subvolumes of the root file system")
{
    const auto of = [](std::string_view more) {
        const File file{std::string{kSmallest} + std::string{more}};
        const auto settings = headless::load_settings(file.path());
        REQUIRE(settings.has_value());
        std::string text{};
        for (const auto& [name, mount] : headless::subvolumes_of(*settings)) {
            text += fmt::format("{}:{} ", name, mount);
        }
        return text;
    };
    CHECK(of("").starts_with("@:/ @home:/home @root:/root @srv:/srv @cache:/var/cache @log:/var/log @tmp:/var/tmp "));
    CHECK(of("root_file_system = \"ext4\"").empty());
    // what a partition of its own holds has no subvolume
    CHECK(of("[[partitions_to_format]]\npartition = \"/dev/vda3\"\nfile_system = \"xfs\"\nmount = \"/var\"\n") == "@:/ @home:/home @root:/root @srv:/srv ");
    CHECK(of("btrfs_subvolumes = [{ name = \"@home\", mount = \"/home\" }, { name = \"@\", mount = \"/\" }]") == "@:/ @home:/home ");

    CHECK(checked("btrfs_subvolumes = [{ name = \"@home\", mount = \"/home\" }]").contains("is missing"));
    CHECK(checked("btrfs_subvolumes = [{ name = \"root\", mount = \"/\" }]").contains("is named \"@\""));
    CHECK(checked("root_file_system = \"xfs\"\nbtrfs_subvolumes = [{ name = \"@\", mount = \"/\" }]").contains("only with"));
    CHECK(checked("btrfs_subvolumes = [{ name = \"@\", mount = \"/\" }, { name = \"@a\", mount = \"/a\" }, { name = \"@a\", mount = \"/b\" }]").contains("named twice"));
}

TEST_CASE("the other settings of the new system are checked")
{
    CHECK(checked("keymap = \"ru\"\nsecond_keymap = \"us\"\nkeymap_switch = \"caps_toggle\"").empty());
    CHECK(checked("second_keymap = \"us\"").contains("another layout"));
    CHECK(checked("second_keymap_variant = \"dvorak\"").contains("`second_keymap_variant`"));
    CHECK(checked("hardware_clock = \"local\"").empty());
    CHECK(checked("hardware_clock = \"localtime\"").contains("`hardware_clock`"));
    CHECK(checked("user_groups = [\"users\", \"docker\"]").empty());
    CHECK(checked("user_groups = [\"no group\"]").contains("`user_groups`"));
    CHECK(checked("user_without_password = true").empty());
    CHECK(checked("user_without_password = true\npassword_hash = \"$6$a$b\"").contains("`user_without_password`"));
    CHECK(checked("boot_loader = \"grub\"\nlist_other_systems = true").empty());
    CHECK(checked("boot_loader = \"limine\"\nlist_other_systems = true").contains("`list_other_systems`"));
    CHECK(checked("root_mount_options = \"noatime,compress=zstd:3\"").empty());
    CHECK(checked("root_mount_options = \"subvol=@\"").contains("`btrfs_subvolumes`"));
    CHECK(checked("root_file_system = \"zfs\"\nroot_mount_options = \"noatime\"").contains("ZFS"));
    CHECK(checked("fstab = \"UUID=1 /home ext4 defaults 0 2\"\nssh_authorized_keys = \"id.pub\"").contains("`ssh_authorized_keys`"));
}

TEST_CASE("the kernel gets the options of a root file system it cannot change later")
{
    headless::Settings settings{};
    settings.kernel_parameters  = "quiet";
    settings.root_mount_options = "noatime";
    CHECK(headless::kernel_command_line(settings) == "quiet");
    settings.root_file_system = "xfs";
    CHECK(headless::kernel_command_line(settings) == "quiet rootflags=noatime");
}

TEST_CASE("the installer's lists are an address or a file beside the settings")
{
    const Directory directory{};
    const auto lists = [&](std::string_view value) {
        const auto settings = headless::load_settings(directory.file("computers/pc.toml", fmt::format("{}package_lists = \"{}\"\n", kSmallest, value)));
        REQUIRE(settings.has_value());
        return settings->package_lists;
    };
    CHECK(lists("https://example.org/net-profiles.toml") == "https://example.org/net-profiles.toml");
    CHECK(lists("../lists.toml").ends_with("/lists.toml"));
    CHECK_FALSE(lists("../lists.toml").contains("computers"));
    CHECK(lists("").empty());
}
