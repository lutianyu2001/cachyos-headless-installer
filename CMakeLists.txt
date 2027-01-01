# SPDX-FileCopyrightText: Copyright (C) 2022-2024 Vladislav Nepogodin
# SPDX-FileCopyrightText: 2026 Tianyu (Sky) Lu
# SPDX-License-Identifier: GPL-3.0-only AND GPL-3.0-or-later
# Modified by Tianyu (Sky) Lu in 2026: builds cachyos-headless-installer from src/headless/.

cmake_minimum_required(VERSION 3.25)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

##
## PROJECT
## name and version
##
project(cachyos-installer
        VERSION 0.13.1
        LANGUAGES CXX)

##
## INCLUDE
##
include(GNUInstallDirs)

include(StandardProjectSettings)
include(CompilerWarnings)
include(EnableCcache)
include(Linker)
include(StaticAnalyzers)
include(Sanitizers)
include(CPM)
include(CosLibrary)

#find_package(PkgConfig REQUIRED)
#pkg_check_modules(
#  GLIBMM
#  REQUIRED
#  IMPORTED_TARGET
#  glibmm-2.4>=2.56.0)

# third-party code is linked in statically.
set(BUILD_SHARED_LIBS OFF)

CPMAddPackage(
  NAME fmt
  GITHUB_REPOSITORY fmtlib/fmt
  GIT_TAG 12.2.0
  EXCLUDE_FROM_ALL YES
)
CPMAddPackage(
  NAME tomlplusplus
  GITHUB_REPOSITORY marzer/tomlplusplus
  GIT_TAG 1e8829b793b66ad17011732a146b8077d379b011
  EXCLUDE_FROM_ALL YES
)
CPMAddPackage(
  NAME spdlog
  GITHUB_REPOSITORY gabime/spdlog
  GIT_TAG v1.17.0
  EXCLUDE_FROM_ALL YES
)
CPMAddPackage(
  NAME rapidjson
  GITHUB_REPOSITORY Tencent/rapidjson
  GIT_TAG 24b5e7a8b27f42fa16b96fc70aade9106cf7102f
  EXCLUDE_FROM_ALL YES
)
CPMAddPackage(
  NAME cpr
  GITHUB_REPOSITORY libcpr/cpr
  GIT_TAG 1.15.1
  EXCLUDE_FROM_ALL YES
)
CPMAddPackage(
  NAME ctre
  GITHUB_REPOSITORY hanickadot/compile-time-regular-expressions
  GIT_TAG v3.11.0
  EXCLUDE_FROM_ALL YES
)
CPMAddPackage(
  NAME yaml-cpp
  GITHUB_REPOSITORY jbeder/yaml-cpp
  GIT_TAG yaml-cpp-0.9.0
  OPTIONS "YAML_CPP_BUILD_TESTS OFF" "YAML_CPP_BUILD_TOOLS OFF" "YAML_CPP_BUILD_CONTRIB OFF" "YAML_CPP_INSTALL OFF"
  EXCLUDE_FROM_ALL YES
)
CPMAddPackage(
  NAME aria2l
  GITHUB_REPOSITORY lutianyu2001/aria2l
  GIT_TAG 379b7922b72c753a7ec64b699c006d0bb5b892a4
  DOWNLOAD_ONLY YES
)
CPMAddPackage(
   NAME doctest
   GITHUB_REPOSITORY doctest/doctest
   GIT_TAG v2.5.3
   EXCLUDE_FROM_ALL YES
)

# back to the cached setting for our own libraries
unset(BUILD_SHARED_LIBS)

include(Aria2l)

##
## CONFIGURATION
##
if(CMAKE_CXX_COMPILER_ID MATCHES ".*Clang")
   set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -flto=thin -fwhole-program-vtables")
   set(CMAKE_EXE_LINKER_FLAGS_RELEASE "${CMAKE_EXE_LINKER_FLAGS_RELEASE} -flto=thin -fwhole-program-vtables")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
   set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -flto -fwhole-program -fuse-linker-plugin")
endif()

# Link this 'library' to set the c++ standard / compile-time options requested
add_library(project_options INTERFACE)
target_compile_features(project_options INTERFACE cxx_std_26)

##
## Target
##
add_executable(${PROJECT_NAME}
   src/definitions.hpp
   src/install_observers.cpp src/install_observers.hpp
   src/headless/ask.cpp src/headless/ask.hpp
   src/headless/boot_entry.cpp src/headless/boot_entry.hpp
   src/headless/downloads.cpp src/headless/downloads.hpp
   src/headless/environment.cpp src/headless/environment.hpp
   src/headless/file_system.cpp src/headless/file_system.hpp
   src/headless/files.cpp src/headless/files.hpp
   src/headless/firewall.cpp src/headless/firewall.hpp
   src/headless/format.cpp src/headless/format.hpp
   src/headless/install.cpp src/headless/install.hpp
   src/headless/keyboard.cpp src/headless/keyboard.hpp
   src/headless/keyring.cpp src/headless/keyring.hpp
   src/headless/licenses.cpp src/headless/licenses.hpp
   src/headless/messages.cpp src/headless/messages.hpp
   src/headless/network.cpp src/headless/network.hpp
   src/headless/others.cpp src/headless/others.hpp
   src/headless/packages.cpp src/headless/packages.hpp
   src/headless/post_install.cpp src/headless/post_install.hpp
   src/headless/prepare.cpp src/headless/prepare.hpp
   src/headless/run.cpp src/headless/run.hpp
   src/headless/scripts.cpp src/headless/scripts.hpp
   src/headless/settings.cpp src/headless/settings.hpp
   src/headless/signals.cpp src/headless/signals.hpp
   src/headless/ssh_keys.cpp src/headless/ssh_keys.hpp
   src/headless/stock.cpp src/headless/stock.hpp
   src/headless/download_directory.cpp src/headless/download_directory.hpp
   src/headless/target.cpp src/headless/target.hpp
   src/main.cpp
   )
# the program's name; the project and its libraries keep theirs
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME cachyos-headless-installer)
# Link this 'library' to use the warnings specified in CompilerWarnings.cmake
add_library(project_warnings INTERFACE)
set_project_warnings(project_warnings)

# Add linker configuration
configure_linker(project_options)

# sanitizer options if supported by compiler
enable_sanitizers(project_options)

# Prepare RapidJSON (RapidJSON is a header-only library)
set(RAPIDJSON_INCLUDE_DIR "${rapidjson_SOURCE_DIR}/include")

# TUI sources and their tests
add_library(tui_includes INTERFACE)
target_include_directories(tui_includes INTERFACE ${CMAKE_SOURCE_DIR}/src ${RAPIDJSON_INCLUDE_DIR})

if(COS_INSTALLER_BUILD_TESTS)
   enable_testing()
endif()

add_subdirectory(gucc)
add_subdirectory(installer-lib)
include(CosInstall)

if(COS_INSTALLER_BUILD_TESTS)
   add_subdirectory(tests)
endif()

# what `--licenses` prints
include(Licenses)
set_source_files_properties(src/headless/licenses.cpp PROPERTIES
   COMPILE_OPTIONS "--embed-dir=${LICENSES_DIR}" OBJECT_DEPENDS ${LICENSES_DIR}/licenses.txt)
if(COS_INSTALLER_BUILD_TESTS)
   add_test(NAME licenses
      COMMAND sh -c "\"$1\" --licenses | cmp - \"$2\"" sh $<TARGET_FILE:${PROJECT_NAME}> ${LICENSES_DIR}/licenses.txt)
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE project_warnings project_options tui_includes spdlog::spdlog fmt::fmt gucc::gucc cachyos::installer-lib
   tomlplusplus::tomlplusplus yaml-cpp::yaml-cpp cpr::cpr aria2l::aria2l)

option(ENABLE_UNITY "Enable Unity builds of projects" OFF)
if(ENABLE_UNITY)
   # Add for any project you want to apply unity builds for
   set_target_properties(${PROJECT_NAME} PROPERTIES UNITY_BUILD ON)
endif()

install(
   TARGETS ${PROJECT_NAME}
   RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# install into staging prefix
if(COS_INSTALLER_BUILD_TESTS AND COS_INSTALL_DEVEL)
  set(_stage ${CMAKE_BINARY_DIR}/consumer-stage)
  set(_shim ${CMAKE_BINARY_DIR}/consumer-fmt)
  file(WRITE ${_shim}/fmt-config.cmake "
if(NOT TARGET fmt::fmt-header-only)
  add_library(fmt::fmt-header-only INTERFACE IMPORTED)
  set_target_properties(fmt::fmt-header-only PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES \"${fmt_SOURCE_DIR}/include\"
    INTERFACE_COMPILE_DEFINITIONS FMT_HEADER_ONLY=1)
endif()
")

  add_test(NAME consumer-install
    COMMAND ${CMAKE_COMMAND} --install ${CMAKE_BINARY_DIR} --prefix ${_stage})

  add_test(NAME consumer-build
    COMMAND ${CMAKE_CTEST_COMMAND}
      --build-and-test ${CMAKE_SOURCE_DIR}/tests/consumer ${CMAKE_BINARY_DIR}/consumer-build
      --build-generator ${CMAKE_GENERATOR}
      --build-options -DCMAKE_PREFIX_PATH=${_stage} -Dfmt_DIR=${_shim}
        -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER} -DCMAKE_CXX_STANDARD=23
        -DCMAKE_BUILD_RPATH=${_stage}/${CMAKE_INSTALL_LIBDIR}
        -DCOS_EXPECTED_VERSION=${CMAKE_PROJECT_VERSION_MAJOR}.${CMAKE_PROJECT_VERSION_MINOR}
      --test-command consumer)

  set_tests_properties(consumer-install PROPERTIES FIXTURES_SETUP consumer_stage)
  set_tests_properties(consumer-build PROPERTIES FIXTURES_REQUIRED consumer_stage)
endif()
