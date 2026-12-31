# SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
# SPDX-License-Identifier: GPL-3.0-or-later

# The library aria2l, which is written in Rust: cargo builds it as a static library with its C interface, and
# `aria2l::aria2l` links it.

find_program(CARGO_EXECUTABLE cargo REQUIRED)

set(_directory ${CMAKE_BINARY_DIR}/aria2l)
set(_library ${_directory}/release/libaria2l.a)
file(GLOB_RECURSE _sources CONFIGURE_DEPENDS ${aria2l_SOURCE_DIR}/src/*.rs)
add_custom_command(
  OUTPUT ${_library}
  COMMAND ${CARGO_EXECUTABLE} rustc --release --locked --features capi --lib --crate-type staticlib --target-dir ${_directory}
  DEPENDS ${_sources} ${aria2l_SOURCE_DIR}/Cargo.toml ${aria2l_SOURCE_DIR}/Cargo.lock
  WORKING_DIRECTORY ${aria2l_SOURCE_DIR}
  COMMENT "Building aria2l"
  VERBATIM)
add_custom_target(aria2l-build DEPENDS ${_library})

add_library(aria2l INTERFACE)
add_library(aria2l::aria2l ALIAS aria2l)
add_dependencies(aria2l aria2l-build)
target_include_directories(aria2l SYSTEM INTERFACE ${aria2l_SOURCE_DIR}/include)
# the library holds all of Rust's standard library, of which little is used
target_link_libraries(aria2l INTERFACE ${_library} m)
target_link_options(aria2l INTERFACE LINKER:--gc-sections)
