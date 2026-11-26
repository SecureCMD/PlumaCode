# liblzma from XZ Utils (0BSD: THIRD_PARTY_LICENSES.md): HX-28, decompressing and compressing
# the hex editor's selection as .xz and .lzma. Downloaded from the official release and
# verified by SHA-256; built here as a static library, without the command-line tools.

include_guard(GLOBAL)
include(FetchContent)
enable_language(C)

set(PLUMACODE_XZ_VERSION 5.8.1)
FetchContent_Declare(xz
    URL https://github.com/tukaani-project/xz/releases/download/v${PLUMACODE_XZ_VERSION}/xz-${PLUMACODE_XZ_VERSION}.tar.gz
    URL_HASH SHA256=507825b599356c10dca1cd720c9d0d0c9d5400b9de300af00e4d1ea150795543
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL)

set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(_plumacode_shared ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF)
set(_plumacode_testing ${BUILD_TESTING})
set(BUILD_TESTING OFF)
set(XZ_NLS OFF)
set(XZ_DOC OFF)
set(XZ_TOOL_XZ OFF)
set(XZ_TOOL_XZDEC OFF)
set(XZ_TOOL_LZMADEC OFF)
set(XZ_TOOL_LZMAINFO OFF)
set(XZ_TOOL_SCRIPTS OFF)
set(XZ_TOOL_SYMLINKS OFF)
set(XZ_TOOL_SYMLINKS_LZMA OFF)
set(XZ_MICROLZMA_ENCODER OFF)
set(XZ_MICROLZMA_DECODER OFF)
set(XZ_LZIP_DECODER OFF)
set(_plumacode_automoc ${CMAKE_AUTOMOC})
set(CMAKE_AUTOMOC OFF)
FetchContent_MakeAvailable(xz)
set(CMAKE_AUTOMOC ${_plumacode_automoc})
set(BUILD_SHARED_LIBS ${_plumacode_shared})
set(BUILD_TESTING ${_plumacode_testing})
