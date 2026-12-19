# Conformance tests for the Markdown parser against the official spec examples.
#
# The spec files are downloaded at configure time (pinned by SHA-256) instead of being
# vendored: the CommonMark spec is CC-BY-SA 4.0 and the GFM spec is CC-BY-SA 4.0 as well.
set(PLUMAMD_SPEC_DIR "${CMAKE_BINARY_DIR}/spec")
set(COMMONMARK_SPEC "${PLUMAMD_SPEC_DIR}/commonmark-0.31.2.txt")
set(GFM_SPEC "${PLUMAMD_SPEC_DIR}/gfm-0.29.0.gfm.13.txt")

if(NOT EXISTS "${COMMONMARK_SPEC}")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/commonmark/commonmark-spec/0.31.2/spec.txt"
        "${COMMONMARK_SPEC}"
        EXPECTED_HASH SHA256=257c41ad946f7a1414a499aca402a1aa8fdac3678532266611348c1cf54f4b80
        TLS_VERIFY ON)
endif()
if(NOT EXISTS "${GFM_SPEC}")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/github/cmark-gfm/0.29.0.gfm.13/test/spec.txt"
        "${GFM_SPEC}"
        EXPECTED_HASH SHA256=7d8e5814befec287ac116786d81ff14e0adc9b13295b4494649e995408fd871c
        TLS_VERIFY ON)
endif()

qt_add_executable(plumamd-spec markdown/spec_runner.cpp)
target_link_libraries(plumamd-spec PRIVATE plumamd)
set_target_properties(plumamd-spec PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
if(MSVC)
    target_compile_options(plumamd-spec PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumamd-spec PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME commonmark_spec COMMAND plumamd-spec "${COMMONMARK_SPEC}" --min-pass 95)
add_test(NAME gfm_extensions_spec
    COMMAND plumamd-spec "${GFM_SPEC}" --gfm --extensions table,tasklist,strikethrough,autolink,tagfilter)
set_tests_properties(commonmark_spec gfm_extensions_spec PROPERTIES PASS_REGULAR_EXPRESSION "SPEC PASSED")
add_test(NAME plumamd_pathological COMMAND plumamd-spec --pathological)
set_tests_properties(plumamd_pathological PROPERTIES TIMEOUT 120 PASS_REGULAR_EXPRESSION "PATHOLOGICAL PASSED")
add_test(NAME plumamd_fuzz COMMAND plumamd-spec --fuzz 100000)
set_tests_properties(plumamd_fuzz PROPERTIES TIMEOUT 300 PASS_REGULAR_EXPRESSION "FUZZ PASSED")

# --- Unit and widget tests (Qt Test) ---
find_package(Qt6 REQUIRED COMPONENTS Test)

function(plumacode_add_test name)
    qt_add_executable(${name} ${ARGN})
    # Application tests get plumamd through plumaapp.
    if(NOT name IN_LIST PLUMACODE_APP_TESTS)
        target_link_libraries(${name} PRIVATE plumamd)
    endif()
    target_link_libraries(${name} PRIVATE Qt6::Test)
    target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/markdown")
    target_compile_definitions(${name} PRIVATE
        PLUMAMD_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/markdown/data"
        PLUMAMD_COMMONMARK_SPEC="${COMMONMARK_SPEC}")
    set_target_properties(${name} PROPERTIES MACOSX_BUNDLE FALSE WIN32_EXECUTABLE FALSE)
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 300)
    if(UNIX AND NOT APPLE)
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endfunction()

plumacode_add_test(tst_textfile core/tst_textfile.cpp)
plumacode_add_test(tst_bytebuffer core/tst_bytebuffer.cpp)
plumacode_add_test(tst_hextools core/tst_hextools.cpp)
plumacode_add_test(tst_hextemplates core/tst_hextemplates.cpp)
plumacode_add_test(tst_hexcodecs core/tst_hexcodecs.cpp)
plumacode_add_test(tst_svgcss core/tst_svgcss.cpp)
plumacode_add_test(tst_hexyara core/tst_hexyara.cpp)
plumacode_add_test(tst_hexpattern core/tst_hexpattern.cpp)
plumacode_add_test(tst_colourcodes core/tst_colourcodes.cpp)
plumacode_add_test(tst_gitparse core/tst_gitparse.cpp)
plumacode_add_test(tst_gitflowplan core/tst_gitflowplan.cpp)
plumacode_add_test(tst_gitlog core/tst_gitlog.cpp)
plumacode_add_test(tst_conflicts core/tst_conflicts.cpp)
target_compile_definitions(tst_hexpattern PRIVATE PLUMACODE_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_hexcodecs PRIVATE plumacodecs)
plumacode_add_test(tst_fidelity markdown/tst_fidelity.cpp markdown/TestSupport.h)
plumacode_add_test(tst_layout markdown/tst_layout.cpp markdown/TestSupport.h)
plumacode_add_test(tst_syntax core/tst_syntax.cpp)
plumacode_add_test(tst_jsonformat core/tst_jsonformat.cpp)
plumacode_add_test(tst_lineindex core/tst_lineindex.cpp)
plumacode_add_test(tst_lines markdown/tst_lines.cpp)
plumacode_add_test(tst_images markdown/tst_images.cpp markdown/TestSupport.h)
plumacode_add_test(tst_editing markdown/tst_editing.cpp markdown/TestSupport.h)
plumacode_add_test(tst_tables markdown/tst_tables.cpp markdown/TestSupport.h)
plumacode_add_test(tst_theme core/tst_theme.cpp)
plumacode_add_test(tst_linediff core/tst_linediff.cpp)
plumacode_add_test(tst_themeimport core/tst_themeimport.cpp core/ThemeImportSamples.h core/ZipSamples.h)
target_link_libraries(tst_themeimport PRIVATE plumacodecs)  # T-17: .vsix archives
plumacode_add_test(tst_textsearch core/tst_textsearch.cpp)
plumacode_add_test(tst_fuzzy core/tst_fuzzy.cpp)
plumacode_add_test(tst_gitignore search/tst_gitignore.cpp)
plumacode_add_test(tst_fileindexer search/tst_fileindexer.cpp)
plumacode_add_test(tst_resultfilter search/tst_resultfilter.cpp)
# R-30: a real WSL distribution, where PLUMACODE_TEST_WSL is set (.github/workflows/wsl.yml).
plumacode_add_test(tst_wsl core/tst_wsl.cpp)
# GH-01..GH-08: GitHub's pull requests, against a fake GitHub on a local port.
find_package(Qt6 REQUIRED COMPONENTS Network)
plumacode_add_test(tst_github github/tst_github.cpp github/FakeGitHub.h)
target_link_libraries(tst_github PRIVATE Qt6::Network)
target_include_directories(tst_github PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/github")
if(TARGET plumacode-agent)
    plumacode_add_test(tst_bootstrap core/tst_bootstrap.cpp)
    target_compile_definitions(tst_bootstrap PRIVATE PLUMACODE_AGENT_PATH="$<TARGET_FILE:plumacode-agent>")
    add_dependencies(tst_bootstrap plumacode-agent)
    # A fake ssh (a sh script) runs the agent on this machine.
    plumacode_add_test(tst_remote core/tst_remote.cpp)
    target_compile_definitions(tst_remote PRIVATE PLUMACODE_AGENT_PATH="$<TARGET_FILE:plumacode-agent>"
        FAKE_SSH_PATH="${CMAKE_CURRENT_SOURCE_DIR}/core/fake-ssh.sh")
    add_dependencies(tst_remote plumacode-agent)
endif()

# Application tests (windows, tabs, files).
function(plumacode_add_app_test name)
    list(APPEND PLUMACODE_APP_TESTS ${name})
    plumacode_add_test(${name} ${ARGN} app/AppTestSupport.cpp)
    target_link_libraries(${name} PRIVATE plumaapp)
endfunction()

plumacode_add_app_test(tst_documenttab app/tst_documenttab.cpp)
if(TARGET plumacode-agent)
    plumacode_add_app_test(tst_remotewindow app/tst_remotewindow.cpp)
    target_compile_definitions(tst_remotewindow PRIVATE PLUMACODE_AGENT_PATH="$<TARGET_FILE:plumacode-agent>"
        FAKE_SSH_PATH="${CMAKE_CURRENT_SOURCE_DIR}/core/fake-ssh.sh")
    add_dependencies(tst_remotewindow plumacode-agent)
    # GT-44: git repositories on a server.
    plumacode_add_app_test(tst_gitremote app/tst_gitremote.cpp app/GitTestRepo.h)
    target_compile_definitions(tst_gitremote PRIVATE PLUMACODE_AGENT_PATH="$<TARGET_FILE:plumacode-agent>"
        FAKE_SSH_PATH="${CMAKE_CURRENT_SOURCE_DIR}/core/fake-ssh.sh")
    add_dependencies(tst_gitremote plumacode-agent)
endif()
plumacode_add_app_test(tst_mainwindow app/tst_mainwindow.cpp)
plumacode_add_app_test(tst_editcommands app/tst_editcommands.cpp)
plumacode_add_app_test(tst_sublimeedit app/tst_sublimeedit.cpp)
plumacode_add_app_test(tst_keymap app/tst_keymap.cpp)
plumacode_add_app_test(tst_tasks app/tst_tasks.cpp)
plumacode_add_app_test(tst_language app/tst_language.cpp)
plumacode_add_app_test(tst_mnemonics app/tst_mnemonics.cpp)
plumacode_add_app_test(tst_changemarks app/tst_changemarks.cpp)
plumacode_add_app_test(tst_themeeditor app/tst_themeeditor.cpp)
plumacode_add_app_test(tst_accessibility app/tst_accessibility.cpp)
plumacode_add_app_test(tst_palette app/tst_palette.cpp)
plumacode_add_app_test(tst_session app/tst_session.cpp)
plumacode_add_app_test(tst_sidebar app/tst_sidebar.cpp)
plumacode_add_app_test(tst_filetree app/tst_filetree.cpp)
plumacode_add_app_test(tst_gotoanything app/tst_gotoanything.cpp)
plumacode_add_app_test(tst_findinfiles app/tst_findinfiles.cpp)
plumacode_add_app_test(tst_splitview app/tst_splitview.cpp)
plumacode_add_app_test(tst_windows app/tst_windows.cpp)
plumacode_add_app_test(tst_sublimekeys app/tst_sublimekeys.cpp)
# It presses window shortcuts, which need an active window: offscreen, every system has one.
set_tests_properties(tst_sublimekeys PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
plumacode_add_app_test(tst_dosnav app/tst_dosnav.cpp)
# F6 and Esc move the focus, which needs an active window: offscreen, as above.
set_tests_properties(tst_dosnav PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
plumacode_add_app_test(tst_settings app/tst_settings.cpp)
plumacode_add_app_test(tst_markdowntabs app/tst_markdowntabs.cpp)
plumacode_add_app_test(tst_imagepreview app/tst_imagepreview.cpp)
plumacode_add_app_test(tst_fileopen app/tst_fileopen.cpp)
plumacode_add_app_test(tst_hexeditor app/tst_hexeditor.cpp)
plumacode_add_app_test(tst_gitrepository app/tst_gitrepository.cpp app/GitTestRepo.h)
plumacode_add_app_test(tst_gitwindow app/tst_gitwindow.cpp app/GitTestRepo.h)
plumacode_add_app_test(tst_gitflow app/tst_gitflow.cpp app/GitTestRepo.h)
plumacode_add_app_test(tst_multirepo app/tst_multirepo.cpp app/GitTestRepo.h)
plumacode_add_app_test(tst_resourceusage app/tst_resourceusage.cpp)
if(WIN32)
    # TW-01: the pseudo console, with Windows' own programs.
    plumacode_add_app_test(tst_conpty app/tst_conpty.cpp)
else()
    plumacode_add_app_test(tst_terminal app/tst_terminal.cpp)
    target_link_libraries(tst_terminal PRIVATE plumacode_vterm)
endif()
plumacode_add_app_test(tst_smoothscroll app/tst_smoothscroll.cpp)
target_compile_definitions(tst_smoothscroll PRIVATE PLUMACODE_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
plumacode_add_app_test(tst_githubwindow app/tst_githubwindow.cpp app/GitTestRepo.h github/FakeGitHub.h github/GitHubFixtures.h)
target_link_libraries(tst_githubwindow PRIVATE Qt6::Network)
target_include_directories(tst_githubwindow PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/github")
plumacode_add_app_test(tst_urlscheme app/tst_urlscheme.cpp)
plumacode_add_app_test(tst_finderintegration app/tst_finderintegration.cpp)
plumacode_add_app_test(tst_systemintegration app/tst_systemintegration.cpp)
target_compile_definitions(tst_systemintegration PRIVATE PLUMACODE_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
plumacode_add_app_test(tst_commandline app/tst_commandline.cpp)
plumacode_add_app_test(tst_recovery app/tst_recovery.cpp)
plumacode_add_app_test(tst_largefile app/tst_largefile.cpp)
plumacode_add_app_test(tst_hugejson app/tst_hugejson.cpp)
plumacode_add_app_test(tst_largeview app/tst_largeview.cpp)
plumacode_add_app_test(tst_bench2 app/tst_bench2.cpp)
# QA-03, QA-04: memory and CPU in real scenarios.
plumacode_add_app_test(tst_scenarios app/tst_scenarios.cpp)
target_compile_definitions(tst_scenarios PRIVATE PLUMACODE_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
# Timings: alone, not beside other tests.
set_tests_properties(tst_bench2 tst_scenarios tst_hugejson tst_largefile tst_largeview PROPERTIES RUN_SERIAL TRUE)
