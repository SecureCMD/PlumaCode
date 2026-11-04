# plumamd-demo: standalone app to develop and test the Markdown engine (src/markdown).
#
#   plumamd-demo [file.md]   interactive; Ctrl/Cmd+E toggles source mode
#   plumamd-demo --selftest  behaviour checks
#   plumamd-demo --bench     performance checks against the MD-NF targets
qt_add_executable(plumamd-demo main.cpp)
target_link_libraries(plumamd-demo PRIVATE plumamd)
set_target_properties(plumamd-demo PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)

if(MSVC)
    target_compile_options(plumamd-demo PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumamd-demo PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME plumamd_selftest COMMAND plumamd-demo --selftest)
set_tests_properties(plumamd_selftest PROPERTIES TIMEOUT 120 PASS_REGULAR_EXPRESSION "ALL PASSED")
add_test(NAME plumamd_bench COMMAND plumamd-demo --bench)
set_tests_properties(plumamd_bench PROPERTIES TIMEOUT 300 PASS_REGULAR_EXPRESSION "BENCH PASSED")
if(UNIX AND NOT APPLE)
    set_tests_properties(plumamd_selftest plumamd_bench PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
