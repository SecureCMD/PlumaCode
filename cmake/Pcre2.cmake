# PCRE2 (BSD license): the regular expressions of the shared search core (src/shared), the
# same engine Qt's QRegularExpression uses. Downloaded from the official release and verified
# by SHA-256; built here as a small static library, 8-bit code units (UTF-8), Unicode, no JIT
# (the signed macOS app may not map executable memory, so Qt's runs without JIT there too).
# Included by the app and by the agent (agent/CMakeLists.txt).

include_guard(GLOBAL)
include(FetchContent)
enable_language(C)

set(PLUMACODE_PCRE2_VERSION 10.49)
FetchContent_Declare(pcre2
    URL https://github.com/PCRE2Project/pcre2/releases/download/pcre2-${PLUMACODE_PCRE2_VERSION}/pcre2-${PLUMACODE_PCRE2_VERSION}.tar.gz
    URL_HASH SHA256=929f0b20e62879252a15886b06c89f1edef61a363cbd5826fb041080a5e557ae
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-add)  # its own CMake project is not used: download only
FetchContent_MakeAvailable(pcre2)

# As NON-AUTOTOOLS-BUILD describes: the generic config and header, the default tables.
set(_pcre2_gen "${CMAKE_BINARY_DIR}/pcre2-generated")
configure_file("${pcre2_SOURCE_DIR}/src/config.h.generic" "${_pcre2_gen}/config.h" COPYONLY)
configure_file("${pcre2_SOURCE_DIR}/src/pcre2.h.generic" "${_pcre2_gen}/pcre2.h" COPYONLY)
configure_file("${pcre2_SOURCE_DIR}/src/pcre2_chartables.c.dist" "${_pcre2_gen}/pcre2_chartables.c" COPYONLY)

set(_pcre2_sources "${_pcre2_gen}/pcre2_chartables.c")
foreach(name auto_possess chkdint compile compile_cgroup compile_class config context convert dfa_match
             error extuni find_bracket jit_compile maketables match match_data match_next newline ord2utf
             pattern_info script_run serialize string_utils study substitute substring tables ucd
             valid_utf xclass)
    list(APPEND _pcre2_sources "${pcre2_SOURCE_DIR}/src/pcre2_${name}.c")
endforeach()

add_library(plumacode_pcre2 STATIC ${_pcre2_sources})
target_include_directories(plumacode_pcre2 PRIVATE "${pcre2_SOURCE_DIR}/src" PUBLIC "${_pcre2_gen}")
target_compile_definitions(plumacode_pcre2
    PRIVATE HAVE_CONFIG_H SUPPORT_UNICODE HAVE_STDINT_H=1 HAVE_INTTYPES_H=1
    PUBLIC PCRE2_CODE_UNIT_WIDTH=8 PCRE2_STATIC)
set_target_properties(plumacode_pcre2 PROPERTIES POSITION_INDEPENDENT_CODE ON C_STANDARD 11)
if(MSVC)
    target_compile_options(plumacode_pcre2 PRIVATE /W0)
else()
    target_compile_options(plumacode_pcre2 PRIVATE -w)  # third-party code: its warnings are not ours
endif()
