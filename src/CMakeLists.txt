# plumacore: platform-independent building blocks shared by the editors.
qt_add_library(plumacore STATIC
    core/Indentation.cpp
    core/Indentation.h
    core/FuzzyMatcher.cpp
    core/FuzzyMatcher.h
    core/Jsonc.cpp
    core/Jsonc.h
    core/LanguageRegistry.cpp
    core/LanguageRegistry.h
    core/Settings.cpp
    core/Settings.h
    core/SyntaxHighlighter.cpp
    core/SyntaxHighlighter.h
    core/TextFile.cpp
    core/TextFile.h
    core/TextSearch.cpp
    core/TextSearch.h
    core/Theme.cpp
    core/Theme.h
    search/FileIndexer.cpp
    search/FindInFiles.cpp
    search/FindInFiles.h
    search/FileIndexer.h
    search/GitIgnore.cpp
    search/GitIgnore.h
)
qt_add_resources(plumacore "themes"
    PREFIX "/themes"
    BASE "${PROJECT_SOURCE_DIR}/resources/themes"
    FILES
        "${PROJECT_SOURCE_DIR}/resources/themes/light.jsonc"
        "${PROJECT_SOURCE_DIR}/resources/themes/dark.jsonc")
qt_add_resources(plumacore "settings"
    PREFIX "/settings"
    BASE "${PROJECT_SOURCE_DIR}/resources/settings"
    FILES
        "${PROJECT_SOURCE_DIR}/resources/settings/default-settings.jsonc")
target_include_directories(plumacore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(plumacore PRIVATE "${scintilla_SOURCE_DIR}/include")
target_link_libraries(plumacore PUBLIC Qt6::Core lexilla)
if(MSVC)
    target_compile_options(plumacore PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumacore PRIVATE -Wall -Wextra -Wpedantic)
endif()

# plumamd: native Markdown live-preview engine (design decision 002).
qt_add_library(plumamd STATIC
    markdown/MarkdownView.cpp
    markdown/MarkdownView.h
    markdown/MdLayout.cpp
    markdown/MdLayout.h
    markdown/MdHtml.cpp
    markdown/MdHtml.h
    markdown/MdImages.cpp
    markdown/MdImages.h
    markdown/MdInlines.cpp
    markdown/MdInlines.h
    markdown/MdLines.cpp
    markdown/MdLines.h
    markdown/MdOutline.cpp
    markdown/MdOutline.h
    markdown/MdParser.cpp
    markdown/MdParser.h
    markdown/MdText.cpp
    markdown/MdText.h
    markdown/MdTree.cpp
    markdown/MdTree.h
)
target_include_directories(plumamd PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(plumamd PUBLIC Qt6::Widgets plumacore PRIVATE Qt6::Svg Qt6::Network)
if(MSVC)
    target_compile_options(plumamd PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumamd PRIVATE -Wall -Wextra -Wpedantic)
endif()

# plumaapp: the editor application (windows, tabs, menus), as a library so tests can drive it.
qt_add_library(plumaapp STATIC
    app/FileOpenHandler.cpp
    app/FileOpenHandler.h
    app/Keymap.cpp
    app/NewFile.cpp
    app/NewFile.h
    app/Keymap.h
    app/RecoveryStore.cpp
    app/RecoveryStore.h
    app/SessionStore.cpp
    app/SessionStore.h
    app/SettingsStore.cpp
    app/SettingsStore.h
    app/StartupBench.cpp
    app/StartupBench.h
    app/UrlRequest.cpp
    app/UrlRequest.h
    app/WindowManager.cpp
    app/WindowManager.h
    editor/EditorCommands.cpp
    editor/EditorView.cpp
    editor/EditorView.h
    ui/CommandRegistry.cpp
    ui/CommandRegistry.h
    ui/DocumentTab.cpp
    ui/DocumentTab.h
    ui/FindBar.cpp
    ui/FindInFilesPanel.cpp
    ui/FindInFilesPanel.h
    ui/FindBar.h
    ui/GoToLineBar.cpp
    ui/GoToLineBar.h
    ui/MarkdownTarget.cpp
    ui/MarkdownTarget.h
    ui/InfoBar.cpp
    ui/InfoBar.h
    ui/MainWindow.cpp
    ui/MainWindow.h
    ui/NewFileDialog.cpp
    ui/NewFileDialog.h
    ui/QuickPanel.cpp
    ui/SideBar.cpp
    ui/SideBar.h
    ui/QuickPanel.h
    ui/StatusBar.cpp
    ui/StatusBar.h
)
qt_add_resources(plumaapp "keymaps"
    PREFIX "/keymaps"
    BASE "${PROJECT_SOURCE_DIR}/resources/keymaps"
    FILES
        "${PROJECT_SOURCE_DIR}/resources/keymaps/default-keybindings.jsonc")
target_include_directories(plumaapp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(plumaapp PUBLIC Qt6::Widgets scintilla_qt plumacore plumamd)
if(MSVC)
    target_compile_options(plumaapp PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumaapp PRIVATE -Wall -Wextra -Wpedantic)
endif()

qt_add_executable(plumacode main.cpp)
target_compile_definitions(plumacode PRIVATE PLUMACODE_VERSION="${PROJECT_VERSION}")
target_link_libraries(plumacode PRIVATE plumaapp)

if(MSVC)
    target_compile_options(plumacode PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumacode PRIVATE -Wall -Wextra -Wpedantic)
endif()

set_target_properties(plumacode PROPERTIES
    OUTPUT_NAME "PlumaCode"
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME "PlumaCode"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.plumacode.app"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_INFO_PLIST "${PROJECT_SOURCE_DIR}/resources/macos/Info.plist.in")
if(APPLE)
    # The oldest macOS the build runs on, as the binary says (LSMinimumSystemVersion).
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        set(PLUMACODE_MACOS_MINIMUM "${CMAKE_OSX_DEPLOYMENT_TARGET}")
    else()
        execute_process(COMMAND sw_vers -productVersion OUTPUT_VARIABLE PLUMACODE_MACOS_MINIMUM
                        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
endif()

# Smoke test + startup benchmark: opens a file, waits for the first paint, reports and exits.
add_test(NAME startup_smoke
    COMMAND plumacode --bench-startup "${PROJECT_SOURCE_DIR}/CMakeLists.txt")
set_tests_properties(startup_smoke PROPERTIES
    TIMEOUT 30
    PASS_REGULAR_EXPRESSION "first_paint_ms=")
if(UNIX AND NOT APPLE)
    set_tests_properties(startup_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
