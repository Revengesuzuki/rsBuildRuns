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
