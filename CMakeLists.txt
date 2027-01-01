# Copyright (C) 2026 Revengesuzuki
# SPDX-License-Identifier: GPL-3.0-or-later
# Additional terms: see NOTICE

cmake_minimum_required(VERSION 3.20)
project(rsBuildRuns VERSION 3.0.0 LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_library(buildruns STATIC
    src/accept.cpp
    src/check.cpp
    src/cmake.cpp
    src/compare.cpp
    src/csharp.cpp
    src/dependencies.cpp
    src/dotnettools.cpp
    src/folder.cpp
    src/git.cpp
    src/globaljson.cpp
    src/limits.cpp
    src/msbuild.cpp
    src/packages.cpp
    src/presets.cpp
    src/project.cpp
    src/report.cpp
    src/swiftpackage.cpp
    src/text.cpp
    src/unreal.cpp
    src/tasks.cpp
    src/older.cpp
    src/vars.cpp
    src/when.cpp
    src/xcode.cpp
    src/xml.cpp)
target_include_directories(buildruns PUBLIC src)
target_compile_features(buildruns PUBLIC cxx_std_20)
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
target_link_libraries(buildruns PUBLIC Threads::Threads)
target_compile_definitions(buildruns PUBLIC RSBUILDRUNS_VERSION="${PROJECT_VERSION}")
if(MSVC)
    target_compile_options(buildruns PUBLIC /W4 /utf-8 /permissive-)
else()
    target_compile_options(buildruns PUBLIC -Wall -Wextra)
endif()

add_executable(rsbuildruns src/main.cpp)
target_link_libraries(rsbuildruns PRIVATE buildruns)

include(GNUInstallDirs)
install(TARGETS rsbuildruns RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES LICENSE NOTICE DESTINATION ${CMAKE_INSTALL_DOCDIR})

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
