cmake_minimum_required(VERSION 3.24)

project(PlumaCode
    VERSION 0.2.0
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

enable_testing()
add_subdirectory(src)
if(PLUMACODE_BUILD_TOOLS)
    add_subdirectory(tools/plumamd-demo)
    add_subdirectory(tools/make-icons)
endif()
if(PLUMACODE_BUILD_TESTS)
    add_subdirectory(tests)
endif()
