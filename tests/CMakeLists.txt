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

add_executable(accept accept.cpp)
target_link_libraries(accept PRIVATE buildruns)
add_test(NAME accept COMMAND accept $<TARGET_FILE:rsbuildruns> ${CMAKE_CURRENT_BINARY_DIR}/accepting)

add_executable(dependencies dependencies.cpp)
target_link_libraries(dependencies PRIVATE buildruns)
add_test(NAME dependencies COMMAND dependencies $<TARGET_FILE:rsbuildruns> ${CMAKE_CURRENT_BINARY_DIR}/fetching)
set_tests_properties(dependencies PROPERTIES TIMEOUT 600)

add_executable(history EXCLUDE_FROM_ALL history.cpp)
target_link_libraries(history PRIVATE buildruns)

add_executable(misses misses.cpp)
target_link_libraries(misses PRIVATE buildruns)
add_test(NAME misses COMMAND misses)

add_executable(hostile hostile.cpp)
target_link_libraries(hostile PRIVATE buildruns)
add_executable(limits limits.cpp)
target_link_libraries(limits PRIVATE buildruns)
add_test(NAME limits-none COMMAND limits none)
foreach(case time memory)
    add_test(NAME limits-${case} COMMAND limits ${case})
    set_tests_properties(limits-${case} PROPERTIES TIMEOUT 50 PASS_REGULAR_EXPRESSION "so nothing was checked")
endforeach()

foreach(case arguments at call chain changed comments condition conditions directives escapes faas fill flow files folders iar includes items join list long many more named nested number packages propagate replace returns slashes target tasks tools values versions wrappers xcconfig xcode)
    add_test(NAME hostile-${case} COMMAND hostile ${case})
    set_tests_properties(hostile-${case} PROPERTIES TIMEOUT 120)
endforeach()
