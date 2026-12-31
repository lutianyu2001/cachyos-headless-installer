#include "doctest_compatibility.h"

#include "gucc/logger.hpp"
#include "gucc/luks.hpp"
#include "gucc/partition_config.hpp"
#include "gucc/partitioning.hpp"
#include "gucc/process.hpp"
#include "gucc/swap.hpp"
#include "gucc/testing/command_stub.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <spdlog/sinks/callback_sink.h>
#include <spdlog/spdlog.h>

using gucc::fs::FilesystemType;
using gucc::utils::testing::CannedReply;
using gucc::utils::testing::ScopedCommandStub;

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace {

void install_noop_logger() {
    auto callback_sink = std::make_shared<spdlog::sinks::callback_sink_mt>([](const spdlog::details::log_msg&) { });
    auto logger        = std::make_shared<spdlog::logger>("default", callback_sink);
    spdlog::set_default_logger(logger);
    gucc::logger::set_logger(logger);
}

using Lines = std::vector<std::string>;

const auto kCheckAccess = "/usr/bin/wipefs --no-act --all --quiet -- /dev/x"s;

}  // namespace

TEST_CASE("format partition")
{
    install_noop_logger();
    ScopedCommandStub stub;
    stub.on_exact(kCheckAccess, {}).on_prefix("/usr/bin/mkfs."s, {});

    SECTION("vfat splits the mkfs flags and appends the device")
    {
        REQUIRE(gucc::fs::format_partition("/dev/x"sv, FilesystemType::Vfat));
        REQUIRE_EQ(stub.command_lines(), Lines{kCheckAccess, "/usr/bin/mkfs.vfat -F32 /dev/x"});
        REQUIRE_EQ(stub.calls().back().argv, Lines{"/usr/bin/mkfs.vfat", "-F32", "/dev/x"});
    }
    SECTION("btrfs")
    {
        REQUIRE(gucc::fs::format_partition("/dev/x"sv, FilesystemType::Btrfs));
        REQUIRE_EQ(stub.command_lines(), Lines{kCheckAccess, "/usr/bin/mkfs.btrfs -f /dev/x"});
    }
    SECTION("unsupported FS")
    {
        const auto res = gucc::fs::format_partition("/dev/x"sv, FilesystemType::Zfs);
        REQUIRE_FALSE(res);
        REQUIRE_EQ(res.error().code, gucc::ErrorCode::Unsupported);
        REQUIRE(stub.command_lines().empty());
    }
    SECTION("unknown")
    {
        REQUIRE_FALSE(gucc::fs::format_partition("/dev/x"sv, FilesystemType::Unknown));
        REQUIRE(stub.command_lines().empty());
    }
}

TEST_CASE("format_partition propagates failing mkfs")
{
    install_noop_logger();
    ScopedCommandStub stub;
    stub.on_exact(kCheckAccess, {}).on_prefix("/usr/bin/mkfs."s, CannedReply{.exit_code = 1});

    const auto res = gucc::fs::format_partition("/dev/x"sv, FilesystemType::Ext4);
    REQUIRE_FALSE(res);
    REQUIRE_EQ(res.error().code, gucc::ErrorCode::SubprocessFailed);
    CHECK_EQ(stub.count_prefix("/usr/bin/mkfs.ext4 "sv), 1U);
}

TEST_CASE("unverifiable devices stop before the first write")
{
    install_noop_logger();
    ScopedCommandStub stub;

    SECTION("missing target")
    {
        const auto result = gucc::disk::make_clean_partschema("/dev/null/missing"sv, {}, true);
        REQUIRE_FALSE(result);
        CHECK(result.error().context.contains("/dev/null/missing"sv));
        CHECK_EQ(result.error().code, gucc::ErrorCode::FileIo);
    }
    SECTION("not a block device")
    {
        const auto result = gucc::fs::format_partition("/dev/null"sv, FilesystemType::Btrfs);
        REQUIRE_FALSE(result);
        CHECK_EQ(result.error().code, gucc::ErrorCode::InvalidArgument);
        CHECK(result.error().context.contains("/dev/null"sv));
        CHECK_FALSE(gucc::disk::secure_wipe("/dev/null"sv));
        CHECK_FALSE(gucc::disk::run_sfdisk_part("label: gpt\n"sv, "/dev/null"sv));
        CHECK_FALSE(gucc::swap::make_swap_partition({.device = "/dev/null"s}));
        CHECK_FALSE(gucc::crypto::luks_format(gucc::crypto::LuksVersion::Luks2, "test"sv, "/dev/null"sv));
    }
    CHECK(stub.calls().empty());
}

TEST_CASE("dry run accepts a partition that does not exist yet")
{
    install_noop_logger();
    const ScopedCommandStub stub;
    auto& runner = gucc::utils::default_runner();
    runner.set_dry_run(true);
    const auto result = gucc::fs::format_partition("/dev/null/missing"sv, FilesystemType::Btrfs);
    runner.set_dry_run(false);
    CHECK(result);
    CHECK(stub.calls().empty());
}

TEST_CASE("busy device stops erasure and formatting")
{
    install_noop_logger();
    ScopedCommandStub stub;
    stub.on_exact(kCheckAccess, {.output = "Device or resource busy"s, .exit_code = 1});

    const auto erased = gucc::disk::make_clean_partschema("/dev/x"sv, {}, true);
    REQUIRE_FALSE(erased);
    CHECK(erased.error().context.contains("/dev/x"sv));
    CHECK(erased.error().context.contains("busy"sv));

    const auto formatted = gucc::fs::format_partition("/dev/x"sv, FilesystemType::Btrfs);
    REQUIRE_FALSE(formatted);
    CHECK(formatted.error().context.contains("/dev/x"sv));
    CHECK(formatted.error().context.contains("busy"sv));
    CHECK_EQ(stub.command_lines(), Lines{kCheckAccess, kCheckAccess});
}

TEST_CASE("partitioning settles around the locked sfdisk write")
{
    install_noop_logger();
    ScopedCommandStub stub;
    stub.on_prefix(""s, {});
    REQUIRE(gucc::disk::make_clean_partschema("/dev/x"sv, {}, true));
    CHECK_EQ(stub.command_lines(), Lines{
                                       kCheckAccess,
                                       "/usr/bin/dd if=/dev/zero of=/dev/x bs=512 count=1",
                                       "/usr/bin/wipefs --lock -a /dev/x",
                                       "/usr/bin/sgdisk -Zo /dev/x",
                                       "udevadm settle",
                                       "/usr/bin/sfdisk --lock -w always -W always /dev/x",
                                       "udevadm settle",
                                   });
}
