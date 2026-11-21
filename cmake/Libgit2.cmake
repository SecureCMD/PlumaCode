# libgit2 (GPLv2 with a linking exception; it bundles zlib, xdiff (LGPL-2.1+), sha1dc and
# others: THIRD_PARTY_LICENSES.md): DG-14, the "builtin" way of reading a file's version in its
# git repository, for the change marks in the editor's margin. Downloaded from the official
# release and verified by SHA-256; built here as a static library with nothing of the network
# (no HTTPS, SSH or NTLM): PlumaCode only reads local repositories.

include_guard(GLOBAL)
include(FetchContent)
enable_language(C)

set(PLUMACODE_LIBGIT2_VERSION 1.9.7)
FetchContent_Declare(libgit2
    URL https://github.com/libgit2/libgit2/archive/refs/tags/v${PLUMACODE_LIBGIT2_VERSION}.tar.gz
    URL_HASH SHA256=1a4fbe7589e814777ae76b64734ad80f4ecad22cd33a22682a2aaea4ae5375e7
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL)

# Its options, before it is configured. option() keeps a normal variable (CMP0077).
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(_plumacode_shared ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF)
set(BUILD_TESTS OFF)
set(BUILD_CLI OFF)
set(BUILD_EXAMPLES OFF)
set(BUILD_FUZZERS OFF)
set(USE_SSH OFF CACHE STRING "" FORCE)  # a cache string upstream: a plain variable would not stick
set(USE_HTTPS OFF CACHE STRING "" FORCE)  # a cache string upstream: a plain variable would not stick
set(USE_NTLMCLIENT OFF)
set(USE_GSSAPI OFF)
set(USE_ICONV OFF)
set(USE_BUNDLED_ZLIB ON)
set(USE_SHA1 CollisionDetection CACHE STRING "" FORCE)  # a cache string upstream: a plain variable would not stick
set(USE_SHA256 Builtin CACHE STRING "" FORCE)  # a cache string upstream: a plain variable would not stick
set(REGEX_BACKEND builtin CACHE STRING "" FORCE)  # a cache string upstream: a plain variable would not stick
set(USE_HTTP_PARSER builtin CACHE STRING "" FORCE)  # a cache string upstream: a plain variable would not stick
set(STATIC_CRT OFF)  # Qt and PlumaCode use the DLL runtime (/MD)
set(SONAME OFF)
set(USE_NSEC OFF)  # its check fails on Linux with the C standard it sets; mtimes in seconds are enough here
# Its cmake_minimum_required() is older than CMake still supports without a warning.
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
# Not Qt code: no moc for its targets (MSVC would also mix moc's file with its precompiled header).
set(_plumacode_automoc ${CMAKE_AUTOMOC})
set(CMAKE_AUTOMOC OFF)
FetchContent_MakeAvailable(libgit2)
set(CMAKE_AUTOMOC ${_plumacode_automoc})
unset(CMAKE_POLICY_VERSION_MINIMUM)
set(BUILD_SHARED_LIBS ${_plumacode_shared})

add_library(plumacode_libgit2 INTERFACE)
target_link_libraries(plumacode_libgit2 INTERFACE libgit2package)
target_include_directories(plumacode_libgit2 SYSTEM INTERFACE "${libgit2_SOURCE_DIR}/include")
