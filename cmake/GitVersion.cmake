# SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
# SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
# SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
# Modified by Tianyu (Sky) Lu in 2026: the version of a release is its tag.

execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE VERSION_COMMIT_HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)

# The commit a release was made from has its tag, whose version the program then prints as it is.
execute_process(
    COMMAND git describe --tags --exact-match --match "v[0-9]*" --dirty
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE VERSION_TAG
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)

# Get current date
string(TIMESTAMP BUILD_TIMESTAMP "%Y%m%d")

# Check whether we got any revision (which isn't always the case, e.g.
# when someone downloaded a zip file from Github instead of a checkout)
if(VERSION_TAG MATCHES "^v(.+)$")
  set(GIT_VERSION "${CMAKE_MATCH_1}")
elseif("${VERSION_COMMIT_HASH}" STREQUAL "")
  set(GIT_VERSION "${CMAKE_PROJECT_VERSION}-${BUILD_TIMESTAMP}")
else()
  set(GIT_VERSION "${CMAKE_PROJECT_VERSION}-${VERSION_COMMIT_HASH}-${BUILD_TIMESTAMP}")
endif()
