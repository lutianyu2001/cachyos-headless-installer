// SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
// SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
// SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
// Modified by Tianyu (Sky) Lu in 2026: a `file://` URL is read as a local file.

#include "gucc/fetch_file.hpp"
#include "gucc/file_utils.hpp"

#include <chrono>        // for chrono_literals
#include <filesystem>    // for is_regular_file
#include <system_error>  // for error_code

#include <cpr/api.h>
#include <cpr/response.h>
#include <cpr/status_codes.h>
#include <cpr/timeout.h>

using namespace std::string_view_literals;

namespace gucc::fetch {

auto fetch_file(std::string_view url) noexcept -> std::optional<std::string> {
    using namespace std::chrono_literals;

    // a local file is read as one: a curl built for HTTP alone has no `file://`
    static constexpr auto FILE_URL_PREFIX = "file://"sv;
    if (url.starts_with(FILE_URL_PREFIX)) {
        const auto path = url.substr(FILE_URL_PREFIX.size());
        // a fallback that is not there is no error
        std::error_code failed{};
        if (!std::filesystem::is_regular_file(path, failed)) {
            return std::nullopt;
        }
        auto content = file_utils::read_whole_file(path);
        if (content.empty()) {
            return std::nullopt;
        }
        return std::make_optional<std::string>(std::move(content));
    }

    auto timeout     = cpr::Timeout{30s};
    auto response    = cpr::Get(cpr::Url{url}, timeout);
    auto status_code = static_cast<std::int32_t>(response.status_code);

    if (cpr::status::is_success(status_code)) {
        return std::make_optional<std::string>(std::move(response.text));
    }
    return std::nullopt;
}

auto fetch_file_from_url(std::string_view url, std::string_view fallback_url) noexcept -> std::optional<std::string> {
    auto fetch_content = fetch_file(url);
    if (fetch_content) {
        return std::make_optional<std::string>(std::move(*fetch_content));
    }

    fetch_content = fetch_file(fallback_url);
    if (fetch_content) {
        return std::make_optional<std::string>(std::move(*fetch_content));
    }
    return std::nullopt;
}

}  // namespace gucc::fetch
