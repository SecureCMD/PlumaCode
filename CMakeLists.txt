cmake_minimum_required(VERSION 3.24)

project(PlumaCode
    VERSION 3.13.0
    DESCRIPTION "A fast, minimal, open source code editor"
    HOMEPAGE_URL "https://github.com/SecureCMD/PlumaCode"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
endif()

# Qt is linked dynamically to comply with the LGPL-3.0.
# Core5Compat is required by Scintilla's Qt platform layer (QTextCodec, legacy DBCS code pages only).
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Core5Compat Svg Network)
qt_standard_project_setup()

# Qt 6.8's FindWrapOpenGL links the AGL framework unconditionally, but AGL was removed
# from recent macOS SDKs and Qt does not use it. Drop it so linking works with new Xcode.
if(APPLE AND TARGET WrapOpenGL::WrapOpenGL)
    get_target_property(_gl_libs WrapOpenGL::WrapOpenGL INTERFACE_LINK_LIBRARIES)
    if(_gl_libs)
        list(FILTER _gl_libs EXCLUDE REGEX "AGL")
        set_target_properties(WrapOpenGL::WrapOpenGL PROPERTIES INTERFACE_LINK_LIBRARIES "${_gl_libs}")
    endif()
endif()

include(cmake/ThirdParty.cmake)

option(PLUMACODE_BUILD_TOOLS "Build development tools and prototypes" ON)
option(PLUMACODE_BUILD_TESTS "Build the tests (downloads the CommonMark/GFM spec files)" ON)
# R-NF-9: a folder with the agents for every server system (scripts/build-agent.sh), installed
# with the application on Linux. The macOS and Windows packaging scripts copy them themselves.
set(PLUMACODE_AGENTS_DIR "" CACHE PATH "Folder with plumacode-agent-<os>-<arch> to install")

enable_testing()
add_subdirectory(src)
if(PLUMACODE_BUILD_TOOLS)
    add_subdirectory(tools/plumamd-demo)
    add_subdirectory(tools/make-icons)
    add_subdirectory(tools/remote-probe)
    if(NOT WIN32)  # the agent runs on Linux, macOS and FreeBSD servers
        set(PLUMACODE_AGENT_VERSION ${PROJECT_VERSION})
        add_subdirectory(agent)
    endif()
endif()
if(PLUMACODE_BUILD_TESTS)
    add_subdirectory(tests)
endif()
# libFuzzer targets for the parsers (tests/fuzz): needs a clang with libFuzzer; see the "fuzz"
# preset and README (Tests).
option(PLUMACODE_FUZZ "Build the libFuzzer targets (clang with -fsanitize=fuzzer)" OFF)
if(PLUMACODE_FUZZ)
    add_subdirectory(tests/fuzz)
endif()

# LIN-01: `cpack -G DEB` in the build folder makes the .deb (scripts/package-linux.sh deb). It
# depends on the distribution's Qt (6.8 or later: Debian 13, Ubuntu 25.04).
if(UNIX AND NOT APPLE)
    set(CPACK_PACKAGE_NAME "plumacode")
    set(CPACK_PACKAGE_VENDOR "SECURE CODE METADYNAMICS SL")
    set(CPACK_PACKAGE_CONTACT "PlumaCode <https://github.com/SecureCMD/PlumaCode>")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "PlumaCode")
    set(CPACK_STRIP_FILES ON)
    set(CPACK_DEBIAN_FILE_NAME "PlumaCode-${PROJECT_VERSION}-Linux-amd64.deb")
    set(CPACK_DEBIAN_PACKAGE_SECTION "editors")
    set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "${PROJECT_HOMEPAGE_URL}")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    # Qt's platform plugins are not linked, so dpkg-shlibdeps cannot see them: X11 and, for
    # LIN-03, Wayland (without it Qt falls back to XWayland).
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "qt6-qpa-plugins, qt6-wayland")
    set(CPACK_PACKAGE_DESCRIPTION
        "Fast to start and light on memory, with a native Markdown live preview.")
    include(CPack)
endif()
