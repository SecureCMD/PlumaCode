add_subdirectory(shared)

# plumacore: platform-independent building blocks shared by the editors.
qt_add_library(plumacore STATIC
    core/ByteBuffer.cpp
    core/ByteBuffer.h
    core/HexTools.cpp
    core/HexTools.h
    core/HexTemplates.cpp
    core/HexTemplates.h
    core/HexTemplatesInternal.h
    core/HexTemplatesMore.cpp
    core/HexPatches.cpp
    core/HexPatches.h
    core/HexRecords.cpp
    core/HexRecords.h
    core/HexYara.cpp
    core/HexYara.h
    core/HexPattern.cpp
    core/HexPattern.h
    core/ColourCodes.cpp
    core/ColourCodes.h
    core/Indentation.cpp
    core/Indentation.h
    core/FuzzyMatcher.cpp
    core/Conflicts.cpp
    core/Conflicts.h
    core/GitFlow.cpp
    core/GitLog.cpp
    core/GitLog.h
    core/GitFlow.h
    core/GitParse.cpp
    core/GitParse.h
    core/FuzzyMatcher.h
    core/JsonFormat.cpp
    core/Jsonc.cpp
    core/Jsonc.h
    core/LanguageRegistry.cpp
    core/LineDiff.cpp
    core/ProcessEnvironment.cpp
    core/ProcessEnvironment.h
    core/LineIndex.cpp
    core/ThemeImport.cpp
    core/ThemeImport.h
    core/WordDiff.cpp
    core/WordDiff.h
    core/LineDiff.h
    core/LanguageRegistry.h
    core/Settings.cpp
    core/SvgCss.cpp
    core/SvgCss.h
    core/Settings.h
    core/SyntaxHighlighter.cpp
    core/SystemMemory.cpp
    core/SyntaxHighlighter.h
    core/TextFile.cpp
    core/TextFile.h
    core/MathExpression.cpp
    core/MathExpression.h
    core/TextSearch.cpp
    core/TextSearch.h
    core/Theme.cpp
    core/Theme.h
    fs/FileSystem.cpp
    fs/FileSystem.h
    fs/Paths.cpp
    fs/Paths.h
    github/GitHub.cpp
    github/GitHub.h
    github/GitHubActions.cpp
    github/GitHubActions.h
    github/WorkflowDispatch.cpp
    github/WorkflowDispatch.h
    github/GitHubAccount.cpp
    github/GitHubAccount.h
    github/GitHubClient.cpp
    github/GitHubClient.h
    github/GitHubSession.cpp
    github/GitHubSession.h
    remote/Connection.cpp
    remote/Connection.h
    remote/RemoteFileSystem.cpp
    remote/RemoteFileSystem.h
    remote/RemotePath.cpp
    remote/RemotePath.h
    remote/SshConfig.cpp
    remote/SshConfig.h
    remote/Wsl.cpp
    remote/Wsl.h
    search/FileIndexer.cpp
    search/FindInFiles.cpp
    search/FindInFiles.h
    search/FileIndexer.h
    search/GitIgnore.cpp
    search/GitIgnore.h
    search/ResultFilter.cpp
    search/ResultFilter.h
)
qt_add_resources(plumacore "themes"
    PREFIX "/themes"
    BASE "${PROJECT_SOURCE_DIR}/resources/themes"
    FILES
        "${PROJECT_SOURCE_DIR}/resources/themes/light.jsonc"
        "${PROJECT_SOURCE_DIR}/resources/themes/dark.jsonc"
        "${PROJECT_SOURCE_DIR}/resources/themes/dos.jsonc")
# T-20: popular VS Code themes, converted (their licences in THIRD_PARTY_LICENSES.md).
file(GLOB bundled_themes CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/resources/themes/bundled/*.jsonc")
qt_add_resources(plumacore "bundled_themes"
    PREFIX "/themes"
    BASE "${PROJECT_SOURCE_DIR}/resources/themes"
    FILES ${bundled_themes})
qt_add_resources(plumacore "settings"
    PREFIX "/settings"
    BASE "${PROJECT_SOURCE_DIR}/resources/settings"
    FILES
        "${PROJECT_SOURCE_DIR}/resources/settings/default-settings.jsonc")
target_include_directories(plumacore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(plumacore PRIVATE "${scintilla_SOURCE_DIR}/include")
target_link_libraries(plumacore PUBLIC Qt6::Core lexilla plumashared PRIVATE Qt6::Network)
# GH-01: the OAuth app to sign in to GitHub with a code (its client ID is not a secret).
set(PLUMACODE_GITHUB_CLIENT_ID "" CACHE STRING "Client ID of the GitHub OAuth app to sign in with a code (empty: only pasted tokens)")
target_compile_definitions(plumacore PRIVATE PLUMACODE_GITHUB_CLIENT_ID="${PLUMACODE_GITHUB_CLIENT_ID}")
# The agent's install folder on servers is named after this version (R-06, R-11).
target_compile_definitions(plumacore PRIVATE PLUMACODE_AGENT_VERSION="${PROJECT_VERSION}")
if(MSVC)
    target_compile_options(plumacore PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumacore PRIVATE -Wall -Wextra -Wpedantic)
endif()

# plumacodecs: the hex editor's tools with libraries of their own: HX-28, compressing and decoding
# bytes, with the zlib libgit2 bundles and liblzma (and T-17, reading .vsix archives); HX-24,
# disassembling, with Capstone.
include("${PROJECT_SOURCE_DIR}/cmake/Libgit2.cmake")
include("${PROJECT_SOURCE_DIR}/cmake/Xz.cmake")
# HX-24: and the disassembler, with Capstone.
include("${PROJECT_SOURCE_DIR}/cmake/Capstone.cmake")
# PDF-01: PDF documents, with LaminaPDF.
include("${PROJECT_SOURCE_DIR}/cmake/LaminaPDF.cmake")
qt_add_library(plumacodecs STATIC core/HexCodecs.cpp core/HexCodecs.h core/HexDisasm.cpp core/HexDisasm.h core/Zip.cpp core/Zip.h)
target_link_libraries(plumacodecs PUBLIC plumacore PRIVATE plumacode_libgit2 liblzma capstone_static)
target_include_directories(plumacodecs SYSTEM PRIVATE "${libgit2_SOURCE_DIR}/deps/zlib" "${xz_SOURCE_DIR}/src/liblzma/api"
                                                      "${capstone_SOURCE_DIR}/include")
if(MSVC)
    target_compile_options(plumacodecs PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumacodecs PRIVATE -Wall -Wextra -Wpedantic)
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
    markdown/MdTable.cpp
    markdown/MdTable.h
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
    app/CommandLine.cpp
    app/CommandLine.h
    app/FileAssociations.cpp
    app/FileAssociations.h
    app/FileOpenHandler.cpp
    app/FileOpenHandler.h
    app/FinderIntegration.cpp
    app/FinderIntegration.h
    app/GitBase.cpp
    app/GitBase.h
    git/GitRepository.cpp
    git/GitRepository.h
    git/GitRunner.cpp
    git/GitRunner.h
    git/RepositorySet.cpp
    git/RepositorySet.h
    app/Keymap.cpp
    app/Tasks.cpp
    app/Tasks.h
    app/Language.cpp
    app/Language.h
    app/NewFile.cpp
    app/NewFile.h
    app/Keymap.h
    app/RecoveryStore.cpp
    app/RecoveryStore.h
    app/SessionStore.cpp
    app/SessionStore.h
    app/SettingsStore.cpp
    app/SettingsStore.h
    app/SingleInstance.cpp
    app/SingleInstance.h
    app/ResourceUsage.cpp
    app/ResourceUsage.h
    app/StartupBench.cpp
    app/StartupBench.h
    app/UrlRequest.cpp
    app/UrlRequest.h
    app/WindowManager.cpp
    app/WindowManager.h
    editor/EditorAccessible.cpp
    editor/EditorAccessible.h
    editor/EditorCommands.cpp
    editor/EditorView.cpp
    editor/PixelFonts.cpp
    editor/PixelFonts.h
    editor/EditorView.h
    editor/IndentFolder.cpp
    editor/JsonLexer.cpp
    editor/LargeTextView.cpp
    editor/IndentFolder.h
    ui/CommandRegistry.cpp
    ui/git/BlameView.cpp
    ui/git/BlameView.h
    ui/git/ChangesView.cpp
    ui/git/ChangesView.h
    ui/git/CommitComposer.cpp
    ui/git/CommitComposer.h
    ui/git/CommitView.cpp
    ui/git/CommitView.h
    ui/git/DiffView.cpp
    ui/git/GitFlowDialogs.cpp
    ui/git/GitFlowDialogs.h
    ui/git/GitInputDialog.cpp
    ui/git/GitInputDialog.h
    ui/git/GitHubDialogs.cpp
    ui/git/GitHubDialogs.h
    ui/git/RunWorkflowDialog.cpp
    ui/git/RunWorkflowDialog.h
    ui/git/RepositoriesPanel.cpp
    ui/git/RepositoriesPanel.h
    ui/git/PullRequestsView.cpp
    ui/git/PullRequestsView.h
    ui/SystemNotice.cpp
    ui/SystemNotice.h
    ui/git/ActionsView.cpp
    ui/git/ActionsView.h
    ui/git/RepositoryActions.cpp
    ui/git/RepositoryGitHub.cpp
    ui/git/DiffView.h
    ui/git/GitSideBar.cpp
    ui/git/GitSideBar.h
    ui/git/HistoryView.cpp
    ui/git/HistoryView.h
    ui/git/RepositoryWindow.cpp
    ui/git/RepositoryWindow.h
    ui/CommandRegistry.h
    ui/DocumentTab.cpp
    ui/DocumentTab.h
    ui/FindBar.cpp
    ui/FindInFilesPanel.cpp
    ui/FindInFilesPanel.h
    ui/FinderIntegrationView.cpp
    ui/FinderIntegrationView.h
    ui/SystemIntegrationPanel.cpp
    ui/SystemIntegrationPanel.h
    ui/FindBar.h
    ui/DosFileDialog.cpp
    ui/DosFileDialog.h
    ui/FunctionKeyBar.cpp
    ui/FunctionKeyBar.h
    ui/HexEditor.cpp
    ui/HexEditor.h
    ui/HexEditorTools.cpp
    ui/HexPicture.cpp
    ui/HexPicture.h
    ui/HexDisassembly.cpp
    ui/HexDisassembly.h
    ui/HexInspector.cpp
    ui/HexInspector.h
    ui/HexMinimap.cpp
    ui/HexMinimap.h
    ui/HexView.cpp
    ui/HexView.h
    ui/MenuBarExtras.cpp
    ui/MenuBarExtras.h
    ui/GoToLineBar.cpp
    ui/GroupGrid.cpp
    ui/TabGroup.cpp
    ui/TabGroup.h
    ui/GroupGrid.h
    ui/GoToLineBar.h
    ui/MarkdownTarget.cpp
    ui/MarkdownTarget.h
    pdf/PdfDocument.cpp
    pdf/PdfDocument.h
    pdf/PdfCanvas.cpp
    pdf/PdfCanvas.h
    pdf/PdfInspector.cpp
    pdf/PdfInspector.h
    pdf/PdfView.cpp
    pdf/PdfView.h
    ui/ImagePreview.cpp
    ui/ImagePreview.h
    ui/InfoBar.cpp
    ui/InfoBar.h
    ui/MainWindow.cpp
    ui/MainWindow.h
    ui/NewFileDialog.cpp
    ui/NewFileDialog.h
    ui/QuickPanel.cpp
    ui/RemoteDialogs.cpp
    ui/RemoteDialogs.h
    ui/FileTreeModel.cpp
    ui/FileTreeModel.h
    ui/SideBar.cpp
    ui/SideBar.h
    ui/QuickPanel.h
    ui/ChangeMarkers.cpp
    ui/LineBlame.cpp
    ui/PullComments.cpp
    ui/ConflictMarkers.cpp
    ui/ConflictMarkers.h
    ui/ChangeMarkers.h
    ui/LineBlame.h
    ui/PullComments.h
    ui/Chrome.cpp
    ui/Chrome.h
    ui/ResourceMonitor.cpp
    ui/ResourceMonitor.h
    ui/StatusBar.cpp
    ui/ThemeEditor.cpp
    ui/ThemeEditor.h
    ui/StatusBar.h
)
# The pixel fonts (editor/PixelFonts.h), loaded only when chosen.
qt_add_resources(plumaapp "fonts"
    PREFIX "/fonts"
    BASE "${PROJECT_SOURCE_DIR}/resources/fonts"
    FILES
        "${PROJECT_SOURCE_DIR}/resources/fonts/Px437_IBM_VGA_8x16.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/Px437_IBM_VGA_9x16.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/Px437_IBM_EGA_8x14.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/Px437_IBM_MDA.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/Px437_ToshibaSat_8x16.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/Px437_IBM_BIOS.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/Px437_Amstrad_PC.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/PxPlus_IBM_VGA_8x16.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/PxPlus_IBM_VGA_9x16.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/PxPlus_IBM_EGA_8x14.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/PxPlus_IBM_MDA.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/PxPlus_ToshibaSat_8x16.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/PxPlus_IBM_BIOS.ttf"
        "${PROJECT_SOURCE_DIR}/resources/fonts/PxPlus_Amstrad_PC.ttf")
# TT-06: the logo shown faint where the documents go, while there are none.
qt_add_resources(plumaapp "logo"
    PREFIX "/logo"
    BASE "${PROJECT_SOURCE_DIR}/resources/icons"
    FILES "${PROJECT_SOURCE_DIR}/resources/icons/plumacode.svg")
qt_add_resources(plumaapp "keymaps"
    PREFIX "/keymaps"
    BASE "${PROJECT_SOURCE_DIR}/resources/keymaps"
    FILES
        "${PROJECT_SOURCE_DIR}/resources/keymaps/default-keybindings.jsonc")
# MAC-06: window tabs and the Window menu (Objective-C++ on macOS).
if(APPLE)
    enable_language(OBJCXX)
    target_sources(plumaapp PRIVATE macos/MacWindows.h macos/MacWindows.mm macos/MacClock.h macos/MacClock.mm
                                    macos/FileAssociationsMac.mm macos/MacNotice.h macos/MacNotice.mm)
    set_source_files_properties(macos/MacWindows.mm macos/MacClock.mm macos/FileAssociationsMac.mm macos/MacNotice.mm
                                PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(plumaapp PRIVATE "-framework AppKit" "-framework UniformTypeIdentifiers" "-framework UserNotifications")
else()
    target_sources(plumaapp PRIVATE macos/MacWindows.h macos/MacWindows.cpp)
endif()
# TM-01: the integrated terminal (a shell on a pseudo-terminal, read by libvterm): forkpty on
# macOS and Linux, a pseudo console (ConPTY) on Windows (TW-01).
include("${PROJECT_SOURCE_DIR}/cmake/Libvterm.cmake")
target_sources(plumaapp PRIVATE terminal/Pty.h terminal/RemotePty.h terminal/RemotePty.cpp
                                terminal/TerminalSession.h terminal/TerminalSession.cpp
                                terminal/TerminalView.h terminal/TerminalView.cpp
                                terminal/Terminals.h terminal/Terminals.cpp)
target_link_libraries(plumaapp PRIVATE plumacode_vterm)
target_compile_definitions(plumaapp PUBLIC PLUMACODE_TERMINAL=1)
if(WIN32)
    target_sources(plumaapp PRIVATE terminal/PtyWin.cpp)
elseif(APPLE)
    target_sources(plumaapp PRIVATE terminal/Pty.cpp)
else()
    target_sources(plumaapp PRIVATE terminal/Pty.cpp)
    target_link_libraries(plumaapp PRIVATE util)  # forkpty (in the C library itself since glibc 2.34)
endif()
# SYS-01: the default application of file types, on Windows in the registry.
if(WIN32)
    target_sources(plumaapp PRIVATE app/FileAssociationsWin.cpp)
    target_link_libraries(plumaapp PRIVATE shlwapi shell32)
endif()
target_include_directories(plumaapp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(plumaapp PUBLIC Qt6::Widgets Qt6::Network scintilla_qt plumacore plumacodecs plumamd PRIVATE Qt6::Svg)
# PDF-01: LaminaPDF, and the fonts it draws non-embedded fonts with.
target_link_libraries(plumaapp PRIVATE LaminaPDF::laminapdf)
qt_add_resources(plumaapp "pdf_fonts"
    PREFIX "/pdf-fonts"
    BASE "${LAMINA_SUBSTITUTE_FONT_DIR}"
    FILES ${PLUMACODE_PDF_FONTS})
# DG-14: reading a file's version in its git repository, built in.
include("${PROJECT_SOURCE_DIR}/cmake/Libgit2.cmake")
target_link_libraries(plumaapp PRIVATE plumacode_libgit2)
target_compile_definitions(plumaapp PRIVATE PLUMACODE_VERSION="${PROJECT_VERSION}")
if(WIN32)
    target_link_libraries(plumaapp PRIVATE psapi)  # StartupBench: GetProcessMemoryInfo
    # WS-14: the Jump List.
    target_sources(plumaapp PRIVATE app/JumpList.h app/JumpList_win.cpp)
    target_link_libraries(plumaapp PRIVATE ole32 shell32)
else()
    target_sources(plumaapp PRIVATE app/JumpList.h app/JumpList.cpp)
endif()
if(MSVC)
    target_compile_options(plumaapp PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumaapp PRIVATE -Wall -Wextra -Wpedantic)
endif()

qt_add_executable(plumacode main.cpp)
set(icons "${PROJECT_SOURCE_DIR}/resources/icons")
if(APPLE)
    # MAC-05: the plumacode command, in Contents/Resources/bin; the icon (CFBundleIconFile).
    target_sources(plumacode PRIVATE "${PROJECT_SOURCE_DIR}/resources/macos/plumacode"
                                     "${icons}/plumacode.icns")
    set_source_files_properties("${PROJECT_SOURCE_DIR}/resources/macos/plumacode" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources/bin")
    set_source_files_properties("${icons}/plumacode.icns" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources")
    # The licenses, in Contents/Resources (Qt's LGPL and the fonts' CC BY-SA ask for them).
    set(licenses "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/THIRD_PARTY_LICENSES.md"
                 "${PROJECT_SOURCE_DIR}/resources/fonts/LICENSE-oldschool-pc-fonts.txt")
    target_sources(plumacode PRIVATE ${licenses})
    set_source_files_properties(${licenses} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
elseif(WIN32)
    # The .exe's icon and version details (Explorer, taskbar, installer).
    string(REPLACE "." "," PLUMACODE_VERSION_COMMAS "${PROJECT_VERSION}.0")
    configure_file("${PROJECT_SOURCE_DIR}/resources/windows/plumacode.rc.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/plumacode.rc" @ONLY)
    target_sources(plumacode PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/plumacode.rc")
else()
    # The window icon on X11 (Wayland takes it from the .desktop file).
    qt_add_resources(plumacode "icon"
        PREFIX "/icons"
        BASE "${icons}/hicolor"
        FILES "${icons}/hicolor/64x64/apps/plumacode.png"
              "${icons}/hicolor/256x256/apps/plumacode.png")
endif()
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
    # NF-04: code nothing calls left out of the executable (LaminaPDF's libraries above all).
    target_link_options(plumacode PRIVATE "$<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:LINKER:-dead_strip>")
endif()
if(UNIX AND NOT APPLE)
    # LIN-01: lowercase, as commands are on Linux (`plumacode file`).
    set_target_properties(plumacode PROPERTIES OUTPUT_NAME "plumacode")
    include(GNUInstallDirs)
    install(TARGETS plumacode RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    # PDF-01: the shared liblaminapdf (see cmake/LaminaPDF.cmake), in a folder of PlumaCode's own.
    install(TARGETS laminapdf LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/plumacode")
    set_target_properties(plumacode PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}/plumacode")
    install(FILES "${PROJECT_SOURCE_DIR}/resources/linux/plumacode.desktop"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    install(DIRECTORY "${icons}/hicolor" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons")
    install(FILES "${icons}/plumacode.svg" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
    install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/THIRD_PARTY_LICENSES.md"
                  "${PROJECT_SOURCE_DIR}/resources/fonts/LICENSE-oldschool-pc-fonts.txt"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/plumacode")
    # In share/, not lib/: they are uploaded to servers, whatever this machine is (and
    # linuxdeploy leaves share/ alone). The application looks for them there.
    if(PLUMACODE_AGENTS_DIR)
        file(GLOB agents "${PLUMACODE_AGENTS_DIR}/plumacode-agent-*")
        if(NOT agents)
            message(FATAL_ERROR "No plumacode-agent-* in PLUMACODE_AGENTS_DIR (${PLUMACODE_AGENTS_DIR})")
        endif()
        install(PROGRAMS ${agents} DESTINATION "${CMAKE_INSTALL_DATADIR}/plumacode/agents")
    endif()
endif()
if(APPLE)
    # The oldest macOS the build runs on, as the binary says (LSMinimumSystemVersion).
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        set(PLUMACODE_MACOS_MINIMUM "${CMAKE_OSX_DEPLOYMENT_TARGET}")
    else()
        execute_process(COMMAND sw_vers -productVersion OUTPUT_VARIABLE PLUMACODE_MACOS_MINIMUM
                        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
endif()

# MAC-02, MAC-03: the Finder Sync extension, in Swift, built with swiftc (one file needs no
# Xcode project) for each architecture of the app and put in Contents/PlugIns. Finder only
# loads it signed and sandboxed: ad hoc here, with Developer ID in scripts/package-macos.sh.
if(APPLE)
    option(PLUMACODE_FINDER_EXTENSION "Build the Finder extension (needs Swift)" ON)
endif()
if(APPLE AND PLUMACODE_FINDER_EXTENSION)
    set(finder_src "${CMAKE_CURRENT_SOURCE_DIR}/macos/FinderExtension")
    set(appex "${CMAKE_CURRENT_BINARY_DIR}/PlumaCodeFinder.appex")
    set(finder_binary "${appex}/Contents/MacOS/PlumaCodeFinder")
    configure_file("${finder_src}/Info.plist.in" "${appex}/Contents/Info.plist" @ONLY)
    set(finder_archs ${CMAKE_OSX_ARCHITECTURES})
    if(NOT finder_archs)
        set(finder_archs ${CMAKE_SYSTEM_PROCESSOR})
    endif()
    set(finder_slices "")
    foreach(arch IN LISTS finder_archs)
        set(slice "${CMAKE_CURRENT_BINARY_DIR}/finder/PlumaCodeFinder-${arch}")
        add_custom_command(
            OUTPUT "${slice}"
            COMMAND xcrun swiftc -target "${arch}-apple-macos${PLUMACODE_MACOS_MINIMUM}" -O
                    -module-name PlumaCodeFinder -parse-as-library -application-extension
                    -framework FinderSync -Xlinker -e -Xlinker _NSExtensionMain
                    "${finder_src}/FinderSync.swift" -o "${slice}"
            DEPENDS "${finder_src}/FinderSync.swift"
            COMMENT "Building the Finder extension (${arch})"
            VERBATIM)
        list(APPEND finder_slices "${slice}")
    endforeach()
    add_custom_command(
        OUTPUT "${finder_binary}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${appex}/Contents/MacOS"
        COMMAND lipo -create ${finder_slices} -output "${finder_binary}"
        DEPENDS ${finder_slices}
        VERBATIM)
    # Into the bundle, signed from the inside out (the extension with its sandbox).
    set(bundle_plugins "$<TARGET_BUNDLE_CONTENT_DIR:plumacode>/PlugIns")
    set(finder_stamp "${CMAKE_CURRENT_BINARY_DIR}/finder/bundled.stamp")
    add_custom_command(
        OUTPUT "${finder_stamp}"
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${bundle_plugins}/PlumaCodeFinder.appex"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${appex}" "${bundle_plugins}/PlumaCodeFinder.appex"
        COMMAND codesign --force --sign - --entitlements "${finder_src}/FinderExtension.entitlements"
                "${bundle_plugins}/PlumaCodeFinder.appex"
        COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:plumacode>"
        COMMAND "${CMAKE_COMMAND}" -E touch "${finder_stamp}"
        DEPENDS "${finder_binary}" "${finder_src}/FinderExtension.entitlements"
                "${appex}/Contents/Info.plist" plumacode
        COMMENT "Adding the Finder extension to PlumaCode.app"
        VERBATIM)
    add_custom_target(plumacode_finder ALL DEPENDS "${finder_stamp}")
    # In the bundle, signed with its sandbox, and the app's signature covers it.
    add_test(NAME finder_extension_bundle
        COMMAND "${CMAKE_COMMAND}" -DAPP=$<TARGET_BUNDLE_DIR:plumacode>
                -P "${PROJECT_SOURCE_DIR}/cmake/CheckFinderExtension.cmake")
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

# NF-09: the interface in Spanish (English is in the sources). The translations go into
# plumaapp, so the tests have them too; Qt's own (qtbase_es) come from the Qt in use.
find_package(Qt6 REQUIRED COMPONENTS LinguistTools)
qt_add_translations(TARGETS plumaapp
    SOURCE_TARGETS plumacore plumacodecs plumamd plumaapp plumacode
    TS_FILES "${PROJECT_SOURCE_DIR}/translations/plumacode_es.ts"
    RESOURCE_PREFIX "/i18n"
    LUPDATE_OPTIONS -no-obsolete -locations none)
set(qt_translations "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}")
if(EXISTS "${qt_translations}/qtbase_es.qm")
    qt_add_resources(plumaapp "qt_translations"
        PREFIX "/i18n"
        BASE "${qt_translations}"
        FILES "${qt_translations}/qtbase_es.qm")
else()
    message(WARNING "No qtbase_es.qm in ${qt_translations}: Qt's own texts stay in English")
endif()
