# Capstone (BSD-3-Clause, with parts from LLVM under its BSD-style license:
# THIRD_PARTY_LICENSES.md): HX-24, the hex editor's disassembler. Downloaded from the official
# release and verified by SHA-256; built here as a static library with only the architectures
# the editor offers, without its tools and tests.

include_guard(GLOBAL)
include(FetchContent)
enable_language(C)

set(PLUMACODE_CAPSTONE_VERSION 5.0.6)
FetchContent_Declare(capstone
    URL https://github.com/capstone-engine/capstone/archive/refs/tags/${PLUMACODE_CAPSTONE_VERSION}.tar.gz
    URL_HASH SHA256=240ebc834c51aae41ca9215d3190cc372fd132b9c5c8aa2d5f19ca0c325e28f9
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL)

set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(_plumacode_shared ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF)
set(BUILD_STATIC_LIBS ON)
set(BUILD_STATIC_RUNTIME OFF)  # Qt and PlumaCode use the DLL runtime (/MD)
set(CAPSTONE_BUILD_TESTS OFF)
set(CAPSTONE_BUILD_CSTOOL OFF)
set(CAPSTONE_BUILD_CSTEST OFF)
set(CAPSTONE_INSTALL OFF)
set(CAPSTONE_BUILD_MACOS_THIN ON)  # the architectures CMake builds for, not always both
set(CAPSTONE_ARCHITECTURE_DEFAULT OFF)
foreach(arch X86 ARM ARM64 MIPS RISCV PPC)
    set(CAPSTONE_${arch}_SUPPORT ON)
endforeach()
set(_plumacode_automoc ${CMAKE_AUTOMOC})
set(CMAKE_AUTOMOC OFF)
FetchContent_MakeAvailable(capstone)
set(CMAKE_AUTOMOC ${_plumacode_automoc})
set(BUILD_SHARED_LIBS ${_plumacode_shared})
