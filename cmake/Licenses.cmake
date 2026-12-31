# SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
# SPDX-License-Identifier: GPL-3.0-or-later

# Writes licenses.txt, which the program carries and prints with `--licenses`: this project's licence, then
# each library built into the program with its version, its licence, where its source is, and its licence text.
# What a static build takes from the system is on the list too: such a build is made on Alpine Linux, whose
# package database names the commit each package was built from.

set(LICENSES_DIR ${CMAKE_BINARY_DIR}/licenses)
string(REPEAT "=" 80 _rule)
string(REPEAT "-" 80 _thin)
file(READ ${CMAKE_SOURCE_DIR}/LICENSE _own)
set(_licenses "cachyos-headless-installer ${GIT_VERSION}
License: GPL-3.0-only AND GPL-3.0-or-later
Source: https://github.com/lutianyu2001/cachyos-headless-installer
${_thin}

Copyright (C) 2022-2024 Vladislav Nepogodin (New-Cli-Installer, GPL-3.0-only)
Copyright (C) 2026 Tianyu (Sky) Lu (GPL-3.0-or-later)

${_own}
The libraries built into the program follow, each with its licence.
")

function(_add_license name version license source)
  set(text "${_licenses}\n${_rule}\n${name} ${version}\nLicense: ${license}\nSource: ${source}\n${_thin}\n\n")
  foreach(file IN LISTS ARGN)
    if(NOT EXISTS ${file})
      message(FATAL_ERROR "${name}: no licence text at \"${file}\"")
    endif()
    file(READ ${file} content)
    string(APPEND text "${content}\n")
  endforeach()
  set(_licenses "${text}" PARENT_SCOPE)
endfunction()

# The version and the source of a fetched library are what CMakeLists.txt names, its text is in what was fetched.
file(READ ${CMAKE_SOURCE_DIR}/CMakeLists.txt _lists)
macro(_add_fetched name license)
  if(NOT _lists MATCHES "NAME ${name}\n *GITHUB_REPOSITORY ([^\n]+)\n *GIT_TAG ([^\n]+)\n")
    message(FATAL_ERROR "CMakeLists.txt does not say where ${name} comes from")
  endif()
  set(_repository "${CMAKE_MATCH_1}")
  set(_tag "${CMAKE_MATCH_2}")
  list(TRANSFORM _texts PREPEND ${${name}_SOURCE_DIR}/)
  _add_license(${name} ${_tag} "${license}" "https://github.com/${_repository}/tree/${_tag}" ${_texts})
endmacro()

set(_texts LICENSE)
_add_fetched(fmt "MIT")
set(_texts LICENSE)
_add_fetched(tomlplusplus "MIT")
set(_texts LICENSE)
_add_fetched(spdlog "MIT")
set(_texts license.txt)
_add_fetched(rapidjson "MIT AND BSD-3-Clause")
set(_texts LICENSE)
_add_fetched(cpr "MIT")
set(_texts LICENSE)
_add_fetched(ctre "Apache-2.0 WITH LLVM-exception")

# yaml-cpp holds a copy of dragonbox, under the same licence, whose copyright line its LICENSE does not have
set(_dragonbox ${yaml-cpp_SOURCE_DIR}/src/contrib/dragonbox.h)
file(STRINGS ${_dragonbox} _notice REGEX "SPDX-FileCopyrightText: .*Junekey Jeon")
if(NOT _notice)
  message(FATAL_ERROR "\"${_dragonbox}\" does not name its author any more")
endif()
string(REGEX REPLACE "^.*SPDX-FileCopyrightText: " "" _notice "${_notice}")
set(_texts LICENSE)
_add_fetched(yaml-cpp "MIT")
string(APPEND _licenses "src/contrib/dragonbox.h: Copyright (c) ${_notice}, under the same licence\n")

# aria2l, and the crates cargo builds into it. One that offers a choice of licences is used under the MIT license.
set(_texts LICENSE)
_add_fetched(aria2l "Apache-2.0")
execute_process(
  COMMAND ${CARGO_EXECUTABLE} tree --locked --features capi --edges normal --prefix none --no-dedupe --format "{p}|{l}"
  WORKING_DIRECTORY ${aria2l_SOURCE_DIR}
  OUTPUT_VARIABLE _crates
  COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCHALL "[^\n]+" _crates "${_crates}")
list(REMOVE_DUPLICATES _crates)
list(SORT _crates)
set(_cargo $ENV{CARGO_HOME})
if(NOT _cargo)
  set(_cargo $ENV{HOME}/.cargo)
endif()
foreach(_crate IN LISTS _crates)
  if(NOT _crate MATCHES "^([^ ]+) v([^ |]+)[^|]*\\|(.*)$")
    message(FATAL_ERROR "cargo named a crate in a form this does not know: \"${_crate}\"")
  endif()
  set(_name ${CMAKE_MATCH_1})
  set(_version ${CMAKE_MATCH_2})
  set(_license "${CMAKE_MATCH_3}")
  if(_name STREQUAL "aria2l")
    continue()
  endif()
  file(GLOB _at ${_cargo}/registry/src/*/${_name}-${_version})
  list(GET _at 0 _at)
  if(_license MATCHES "MIT" AND NOT _license MATCHES "AND")
    file(GLOB _texts ${_at}/LICENSE-MIT*)
    if(NOT _texts)
      file(GLOB _texts ${_at}/LICENSE*)
    endif()
    set(_license "MIT")
  elseif(_license MATCHES "^(ISC|BSD-3-Clause|Apache-2.0 AND ISC)$")
    file(GLOB _texts ${_at}/LICENSE*)
    if(_name STREQUAL "ring")
      list(APPEND _texts ${_at}/src/polyfill/once_cell/LICENSE-MIT)
    endif()
  else()
    message(FATAL_ERROR "${_name}: see whether its licence may be built in: \"${_license}\"")
  endif()
  if(NOT _texts)
    message(FATAL_ERROR "${_name}: no licence text in \"${_at}\"")
  endif()
  _add_license(${_name} ${_version} "${_license}" "https://crates.io/crates/${_name}/${_version}" ${_texts})
endforeach()

# What the system gives a static build: `package` is Alpine's, `text` one of cmake/license-texts/.
function(_add_packaged name package license)
  file(READ /lib/apk/db/installed installed)
  string(FIND "${installed}" "\nP:${package}\n" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "Alpine's package ${package} is not installed")
  endif()
  string(SUBSTRING "${installed}" ${at} -1 installed)
  string(FIND "${installed}" "\n\n" end)
  string(SUBSTRING "${installed}" 0 ${end} installed)
  foreach(field V o c)
    if(NOT installed MATCHES "\n${field}:([^\n]+)")
      message(FATAL_ERROR "the package database does not say where ${package} comes from")
    endif()
    set(${field} "${CMAKE_MATCH_1}")
  endforeach()
  _add_license("${name}" "${V}" "${license}" "https://gitlab.alpinelinux.org/alpine/aports/-/tree/${c}/main/${o}" ${ARGN})
  set(_licenses "${_licenses}" PARENT_SCOPE)
endfunction()

if(COS_BUILD_STATIC)
  if(NOT EXISTS /lib/apk/db/installed)
    message(FATAL_ERROR "a static build is made on Alpine Linux, as Containerfile does it")
  endif()
  FetchContent_GetProperties(curl)
  file(STRINGS ${curl_SOURCE_DIR}/include/curl/curlver.h _curl REGEX "define LIBCURL_VERSION \"")
  string(REGEX REPLACE "^.*\"([^\"]+)\".*$" "\\1" _curl "${_curl}")
  _add_license(curl "${_curl}" "curl" "https://curl.se/download/curl-${_curl}.tar.xz" ${curl_SOURCE_DIR}/COPYING)
  set(_kept ${CMAKE_SOURCE_DIR}/cmake/license-texts)
  _add_packaged(OpenSSL openssl-libs-static "Apache-2.0" ${_kept}/openssl.txt)
  _add_packaged(musl musl-dev "MIT" ${_kept}/musl.txt)
  _add_packaged("Rust's standard library" rust "MIT AND Apache-2.0 WITH LLVM-exception AND Unicode-3.0"
    ${_kept}/rust-standard-library.txt)
  _add_packaged("libstdc++ and libgcc" libstdc++-dev "GPL-3.0-or-later WITH GCC-exception-3.1"
    ${_kept}/gcc-runtime-library-exception.txt)
  string(APPEND _licenses "The GNU General Public License, version 3, stands at the beginning.\n")
endif()

file(CONFIGURE OUTPUT ${LICENSES_DIR}/licenses.txt CONTENT "@_licenses@" @ONLY)
