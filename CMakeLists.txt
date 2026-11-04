cmake_minimum_required(VERSION 3.24)

project(PlumaCode
    VERSION 0.1.0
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
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Core5Compat)
qt_standard_project_setup()

include(cmake/ThirdParty.cmake)

enable_testing()
add_subdirectory(src)
