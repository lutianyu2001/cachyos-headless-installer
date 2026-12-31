# SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
# SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
# SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
# Modified by Tianyu (Sky) Lu in 2026: the test of `format_partition()` is not built.

#############################################################################
# doctest library with the main function to speed up build
#############################################################################

add_library(doctest_main OBJECT unit.cpp)
target_compile_features(doctest_main PUBLIC cxx_std_26)
target_link_libraries(doctest_main PRIVATE doctest::doctest)

add_library(test_device_status OBJECT device_status.cpp)
target_include_directories(test_device_status PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_device_status PRIVATE project_warnings project_options gucc::testing)

#############################################################################
# one executable for each unit test file
#############################################################################

file(GLOB files unit-*.cpp)
# `format_partition()` is commented out in partition_config.cpp: nothing formats, so its test is not built
list(FILTER files EXCLUDE REGEX "unit-partition_config_format\\.cpp$")

set(GUCC_TEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(GUCC_TOP_DIR "${CMAKE_SOURCE_DIR}")

foreach(file ${files})
    get_filename_component(file_basename ${file} NAME_WE)
    string(REGEX REPLACE "unit-([^$]+)" "test-\\1" testcase ${file_basename})

    add_executable(${testcase} $<TARGET_OBJECTS:doctest_main> ${file})
    if(testcase MATCHES "^test-(partition_config_format|swap|host_commands_stubbed)$")
        target_link_libraries(${testcase} PRIVATE test_device_status)
    endif()
    target_include_directories(${testcase} PRIVATE ${GUCC_TOP_DIR}/gucc/src)
    target_compile_definitions(${testcase} PRIVATE DOCTEST_CONFIG_SUPER_FAST_ASSERTS)
    target_compile_options(${testcase} PRIVATE
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wno-deprecated;-Wno-float-equal>
        $<$<CXX_COMPILER_ID:GNU>:-Wno-deprecated-declarations>
    )
    add_definitions(-DGUCC_TEST_DIR="${GUCC_TEST_DIR}")
    add_definitions(-DGUCC_TOP_DIR="${GUCC_TOP_DIR}")
    target_link_libraries(${testcase} PRIVATE project_warnings project_options gucc::testing spdlog::spdlog fmt::fmt doctest::doctest)

    add_test(NAME "${testcase}"
        COMMAND ${testcase} ${DOCTEST_TEST_FILTER} --no-skip
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
endforeach()
