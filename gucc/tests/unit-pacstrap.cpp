// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "doctest_compatibility.h"

#include "gucc/io_utils.hpp"
#include "gucc/logger.hpp"
#include "gucc/process.hpp"
#include "gucc/testing/command_stub.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <spdlog/sinks/callback_sink.h>
#include <spdlog/spdlog.h>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace fs = std::filesystem;

namespace {

// The hooks kept back, looked at while pacstrap runs: they are gone afterwards.
class HookObserver final : public gucc::utils::ExecutionObserver {
 public:
    void on_start(const gucc::utils::CommandInfo& cmd) noexcept override {
        const auto last = cmd.display.rfind("--hookdir ");
        if (last == std::string::npos) {
            return;
        }
        auto rest = std::string{std::string_view{cmd.display}.substr(last + "--hookdir "sv.size())};
        directory = rest.substr(0, rest.find(' '));
        for (const auto& entry : fs::directory_iterator{directory}) {
            CHECK_EQ(fs::read_symlink(entry.path()).string(), "/dev/null"s);
            hooks.push_back(entry.path().filename().string());
        }
        std::ranges::sort(hooks);
    }
    void on_line(const gucc::utils::CommandInfo&, std::string_view) noexcept override { }
    void on_finish(const gucc::utils::CommandInfo&, const gucc::utils::ProcessResult&) noexcept override { }

    std::string directory;
    std::vector<std::string> hooks;
};

struct Ran {
    std::string command;
    std::string directory;
    std::vector<std::string> hooks;
};

auto pacstrap(gucc::utils::PacstrapOptions options) -> Ran {
    auto callback_sink = std::make_shared<spdlog::sinks::callback_sink_mt>([](const spdlog::details::log_msg&) {
        // noop
    });
    auto logger        = std::make_shared<spdlog::logger>("default", callback_sink);
    spdlog::set_default_logger(logger);
    gucc::logger::set_logger(logger);

    gucc::utils::testing::ScopedCommandStub stub;
    stub.on_prefix("/usr/bin/pacstrap"s, {});
    HookObserver observer;
    const auto handle = gucc::utils::default_runner().add_observer(observer);
    CHECK(gucc::utils::run_pacstrap("/mnt"sv, "some packages"sv, "/tmp/some.conf"sv, false, options));
    REQUIRE_EQ(stub.command_lines().size(), 1);
    return {.command = stub.command_lines().front(), .directory = observer.directory, .hooks = observer.hooks};
}

}  // namespace

TEST_CASE("the hooks of boot loaders do not run while packages are installed")
{
    const auto ran = pacstrap({});
    REQUIRE_FALSE(ran.directory.empty());
    CHECK_EQ(ran.hooks, std::vector{"80-limine-efi-deploy.hook"s, "grub.hook"s, "sdboot-kernel-update.hook"s});
    // the new system's own come before, so that ours count
    const auto own = ran.command.find("--hookdir /mnt/etc/pacman.d/hooks");
    REQUIRE(own != std::string::npos);
    CHECK(own < ran.command.find("--hookdir " + ran.directory));
    CHECK_FALSE(ran.command.contains("--noscriptlet"));
    CHECK_FALSE(fs::exists(ran.directory));
}

TEST_CASE("the hook of the initial ramdisks and the install scripts can be left out")
{
    const auto ran = pacstrap({.install_scripts = false, .initramfs_hook = false});
    CHECK(std::ranges::contains(ran.hooks, "90-mkinitcpio-install.hook"s));
    CHECK(ran.command.ends_with(" --noscriptlet"));
}
