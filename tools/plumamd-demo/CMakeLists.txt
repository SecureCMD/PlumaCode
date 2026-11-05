# plumamd-demo: standalone app to develop and test the Markdown engine (src/markdown).
#
#   plumamd-demo [file.md]      interactive; Ctrl/Cmd+E toggles source mode, Ctrl/Cmd+S saves
#   plumamd-demo --bench        performance checks against the MD-NF targets
#   plumamd-demo --dump-lines   prints how every line is classified
# Behaviour tests live in tests/ (tst_layout, tst_fidelity).
qt_add_executable(plumamd-demo main.cpp)
target_link_libraries(plumamd-demo PRIVATE plumamd)
set_target_properties(plumamd-demo PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)

if(MSVC)
    target_compile_options(plumamd-demo PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumamd-demo PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME plumamd_bench COMMAND plumamd-demo --bench)
set_tests_properties(plumamd_bench PROPERTIES TIMEOUT 300 PASS_REGULAR_EXPRESSION "BENCH PASSED")
if(UNIX AND NOT APPLE)
    set_tests_properties(plumamd_bench PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
