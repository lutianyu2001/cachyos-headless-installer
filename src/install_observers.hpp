// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: leaves out messages that only read as errors.

#pragma once

#include "cachyos/session.hpp"

// import gucc
#include "gucc/process.hpp"

#include <functional>   // for function
#include <string_view>  // for string_view

namespace tui::detail {

class LineObserver final : public gucc::utils::ExecutionObserver {
 public:
    using Callback = std::function<void(std::string_view)>;

    explicit LineObserver(Callback on_line) noexcept : m_on_line(std::move(on_line)) { }

    void on_line(const gucc::utils::CommandInfo& cmd, std::string_view line) noexcept override;

 private:
    Callback m_on_line;
};

/// Tells which lines of the programs' output to leave out: messages that read as an error or a warning while nothing
/// is wrong, and whose cause lies in another project's package. They are known by their exact words, so that
/// nothing else is left out with them.
class FalseAlarms final {
 public:
    [[nodiscard]] auto leaves_out(std::string_view line) noexcept -> bool;

 private:
    // the line before was the first of the two pacman prints about the EFI system partition
    bool m_second_line{};
};

class ScriptStdoutObserver final : public cachyos::installer::InstallObserver {
 public:
    explicit ScriptStdoutObserver(bool verbose = false) noexcept : m_verbose(verbose) { }

    void on_start(const gucc::utils::CommandInfo& cmd) noexcept override;
    void on_line(const gucc::utils::CommandInfo& cmd, std::string_view line) noexcept override;
    void on_finish(const gucc::utils::CommandInfo& cmd, const gucc::utils::ProcessResult& result) noexcept override;

    void on_step_begin(cachyos::installer::StepId step, std::size_t index, std::size_t total) noexcept override;
    void on_step_end(cachyos::installer::StepId step, cachyos::installer::StepStatus status, std::string_view detail) noexcept override;

 private:
    [[nodiscard]] auto shown(const gucc::utils::CommandInfo& cmd) const noexcept -> bool;

    // NOTE: read-only queries are shown only when verbose
    bool m_verbose{};
    FalseAlarms m_false_alarms{};
};

}  // namespace tui::detail
