# Phase-0 prototype of the native Markdown live-preview editor (design decision 002).
qt_add_executable(plumamd-proto
    main.cpp
    MarkdownView.cpp
    MarkdownView.h
    MdLayout.cpp
    MdLayout.h
    MdLineParser.cpp
    MdLineParser.h
)
target_link_libraries(plumamd-proto PRIVATE Qt6::Widgets)
set_target_properties(plumamd-proto PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)

if(MSVC)
    target_compile_options(plumamd-proto PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumamd-proto PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME plumamd_proto_selftest COMMAND plumamd-proto --selftest)
set_tests_properties(plumamd_proto_selftest PROPERTIES TIMEOUT 120 PASS_REGULAR_EXPRESSION "ALL PASSED")
if(UNIX AND NOT APPLE)
    set_tests_properties(plumamd_proto_selftest PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
