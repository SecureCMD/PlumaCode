# LaminaPDF (MIT, Secure Code Metadynamics; its third-party components in THIRD_PARTY_LICENSES.md):
# PDF-01, PDF documents in a tab. Downloaded from the tagged release on GitHub and verified by
# SHA-256; built here without its tests, tools and install rules. It fetches its own
# dependencies (libdeflate, zlib, FreeType, libjpeg-turbo, Little-CMS, Liberation fonts) the same
# way at configure time.

include_guard(GLOBAL)
include(FetchContent)

set(PLUMACODE_LAMINAPDF_VERSION 0.5.0)
FetchContent_Declare(laminapdf
    URL https://github.com/SecureCMD/laminapdf/archive/refs/tags/v${PLUMACODE_LAMINAPDF_VERSION}.tar.gz
    URL_HASH SHA256=020f5cdc11553e40ef153394c4d39410561651f9eb464a8464d50e0c82f54181
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    # Universal macOS builds: see cmake/LaminaPDFPatch.cmake.
    PATCH_COMMAND ${CMAKE_COMMAND} -P "${CMAKE_CURRENT_LIST_DIR}/LaminaPDFPatch.cmake"
    EXCLUDE_FROM_ALL)

set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(LAMINA_WERROR OFF)     # our compilers are not theirs: warnings stay warnings
set(LAMINA_TESTS OFF)
set(LAMINA_TOOLS OFF)
set(LAMINA_AI_TOOLS OFF)
set(LAMINA_VIEWER OFF)
set(LAMINA_INSTALL OFF)
# Linux: a shared liblaminapdf that exports only lp_* (it links with --exclude-libs,ALL). Linked
# statically, its FreeType, zlib and libjpeg would take the place of the system's ones Qt uses.
# macOS and Windows keep each library's symbols apart: static there.
set(_plumacode_shared ${BUILD_SHARED_LIBS})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(BUILD_SHARED_LIBS ON)
else()
    set(BUILD_SHARED_LIBS OFF)
endif()
set(_plumacode_automoc ${CMAKE_AUTOMOC})
set(CMAKE_AUTOMOC OFF)
# libgit2 leaves CMAKE_C_STANDARD 90 in the cache for the whole build; FreeType and Little-CMS need
# inline. A normal variable hides the cache entry while LaminaPDF and its dependencies are added.
set(CMAKE_C_STANDARD 11)
FetchContent_MakeAvailable(laminapdf)
unset(CMAKE_C_STANDARD)
set(CMAKE_AUTOMOC ${_plumacode_automoc})
set(BUILD_SHARED_LIBS ${_plumacode_shared})

# The substitutes for fonts a PDF names but does not embed (SIL OFL), which LaminaPDF fetched:
# compiled into the application and written to a folder the first time a PDF opens.
# LAMINA_SUBSTITUTE_FONT_DIR: LaminaPDF's own (a global cache entry), where it fetched them.
file(GLOB PLUMACODE_PDF_FONTS "${LAMINA_SUBSTITUTE_FONT_DIR}/*.ttf")
if(NOT PLUMACODE_PDF_FONTS)
    message(FATAL_ERROR "LaminaPDF's substitute fonts were not found (${LAMINA_SUBSTITUTE_FONT_DIR})")
endif()
