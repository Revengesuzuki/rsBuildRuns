# Copyright (C) 2026 Revengesuzuki
# SPDX-License-Identifier: GPL-3.0-or-later
# Additional terms: see NOTICE

add_executable(readers readers.cpp)
target_link_libraries(readers PRIVATE buildruns)
add_test(NAME readers COMMAND readers)

add_executable(repository repository.cpp)
target_link_libraries(repository PRIVATE buildruns)
add_executable(marker marker.cpp)
add_test(NAME repository COMMAND repository $<TARGET_FILE:rsbuildruns> ${CMAKE_CURRENT_BINARY_DIR}/scratch $<TARGET_FILE:marker>)

add_executable(history EXCLUDE_FROM_ALL history.cpp)
target_link_libraries(history PRIVATE buildruns)

add_executable(misses misses.cpp)
target_link_libraries(misses PRIVATE buildruns)
add_test(NAME misses COMMAND misses)

# Only on this branch: the same test with the git.cpp of 0.24.0
get_target_property(sources buildruns SOURCES)
list(REMOVE_ITEM sources src/git.cpp)
list(TRANSFORM sources PREPEND ${PROJECT_SOURCE_DIR}/)
add_executable(before git_before.cpp ${PROJECT_SOURCE_DIR}/src/main.cpp ${sources})
target_include_directories(before PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_features(before PRIVATE cxx_std_20)
target_compile_definitions(before PRIVATE RSBUILDRUNS_VERSION="before")
if(MSVC)
    target_compile_options(before PRIVATE /utf-8 /permissive-)
endif()
add_test(NAME before COMMAND repository $<TARGET_FILE:before> ${CMAKE_CURRENT_BINARY_DIR}/scratch-before $<TARGET_FILE:marker>)
