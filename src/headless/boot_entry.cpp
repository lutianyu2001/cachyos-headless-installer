// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-or-later

#include "headless/boot_entry.hpp"
#include "headless/files.hpp"
#include "headless/messages.hpp"
#include "headless/run.hpp"

#include <algorithm>  // for equal, find_if
#include <cctype>     // for tolower

#include <fmt/format.h>

using namespace std::string_literals;
using namespace std::string_view_literals;

namespace headless {

namespace {

// the entries of the boot order, the first to start first
auto boot_order() noexcept -> std::vector<std::string> {
    std::vector<std::string> order{};
    for (const auto line : lines_of(run({"efibootmgr"}, {.quiet = true}).output)) {
        if (auto rest = line; rest.starts_with("BootOrder: "sv)) {
            rest.remove_prefix("BootOrder: "sv.size());
            while (!rest.empty()) {
                const auto end = rest.find(',');
                order.emplace_back(trimmed(rest.substr(0, end)));
                rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
            }
        }
    }
    return order;
}

auto same_entry(std::string_view left, std::string_view right) noexcept -> bool {
    return std::ranges::equal(left, right, [](char one, char other) {
        return std::tolower(static_cast<unsigned char>(one)) == std::tolower(static_cast<unsigned char>(other));
    });
}

}  // namespace

auto first_boot_entry() noexcept -> std::string {
    const auto order = boot_order();
    return order.empty() ? std::string{} : order.front();
}

auto set_boot_entry(const Prepared& prepared) noexcept -> std::expected<std::string, std::string> {
    const auto& target = prepared.target;
    const auto& wanted = prepared.settings.boot_entry;
    auto entry         = boot_entry(target, target.loader);
    if (wanted == "none"sv) {
        return entry;
    }
    auto order = boot_order();
    if (entry.empty()) {
        const auto number = std::string{trimmed(read_file(fmt::format("/sys/class/block/{}/partition", target.esp_dev.substr(target.esp_dev.rfind('/') + 1))))};
        static_cast<void>(run({"efibootmgr", "-q", "--create", "--disk", target.disk_dev, "--part", number, "--label", "CachyOS",
            "--loader", target.loader}));
        entry = boot_entry(target, target.loader);
        if (entry.empty()) {
            return std::unexpected("the firmware did not take the boot entry; CachyOS is installed, add one in the firmware's setup"s);
        }
        msg2(fmt::format("added the boot entry `Boot{}` (CachyOS)", entry));
    }
    const bool listed = std::ranges::any_of(order, [&](const std::string& other) { return same_entry(other, entry); });
    if (wanted == "first"sv) {
        std::erase_if(order, [&](const std::string& other) { return same_entry(other, entry); });
        order.insert(order.begin(), entry);
    } else if (!listed) {
        order.push_back(entry);
    }
    std::string joined{};
    for (const auto& other : order) {
        joined += joined.empty() ? "" : ",";
        joined += other;
    }
    if (!run({"efibootmgr", "-q", "--bootorder", joined}).ok()) {
        return std::unexpected(fmt::format("could not set the firmware's boot order; CachyOS is installed, its entry is `Boot{}`", entry));
    }
    return entry;
}

}  // namespace headless
