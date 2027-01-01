# SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
# SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
# SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
# Modified by Tianyu (Sky) Lu in 2026: builds the tests of src/headless/.

list(APPEND test_SOURCES
        ${CMAKE_SOURCE_DIR}/src/install_observers.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/download_directory.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/downloads.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/files.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/firewall.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/keyboard.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/keyring.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/messages.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/network.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/packages.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/run.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/settings.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/signals.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/ssh_keys.cpp
        ${CMAKE_SOURCE_DIR}/src/headless/stock.cpp
)

add_library(test_libreq STATIC ${test_SOURCES})
target_link_libraries(test_libreq PUBLIC tui_includes cachyos-installer-lib_static PRIVATE project_warnings project_options spdlog::spdlog fmt::fmt ctre::ctre tomlplusplus::tomlplusplus yaml-cpp::yaml-cpp aria2l::aria2l)
if(NOT ENABLE_DEVENV)
  target_link_libraries(test_libreq PRIVATE cpr::cpr)
endif()

#############################################################################
# one executable for each unit test file
#############################################################################

file(GLOB files unit-*.cpp)

foreach(file ${files})
    get_filename_component(file_basename ${file} NAME_WE)
    string(REGEX REPLACE "unit-([^$]+)" "test-\\1" testcase ${file_basename})

    add_executable(${testcase} ${file})
    target_compile_options(${testcase} PRIVATE
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wno-deprecated;-Wno-float-equal>
        $<$<CXX_COMPILER_ID:GNU>:-Wno-deprecated-declarations>
    )
    target_include_directories(${testcase} PRIVATE ${CMAKE_SOURCE_DIR}/gucc/tests)
    target_link_libraries(${testcase} PRIVATE project_warnings project_options test_libreq gucc::testing spdlog::spdlog fmt::fmt ctre::ctre tomlplusplus::tomlplusplus doctest::doctest)
    if(NOT ENABLE_DEVENV)
      target_link_libraries(${testcase} PRIVATE cpr::cpr)
    endif()

    add_test(NAME "${testcase}"
        COMMAND ${testcase} ${DOCTEST_TEST_FILTER} --no-skip
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
endforeach()
