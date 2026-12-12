# libvterm (MIT): the terminal emulator behind the integrated terminal (TM-03): it reads what the
# shell writes (VT100/xterm escape sequences) into a screen of cells, and turns keys into what the
# shell expects. Downloaded from the official release and verified by SHA-256; built here as a
# small static library (its encoding tables come generated in the release).

include_guard(GLOBAL)
include(FetchContent)
enable_language(C)

set(PLUMACODE_LIBVTERM_VERSION 0.3.3)
FetchContent_Declare(libvterm
    URL https://www.leonerd.org.uk/code/libvterm/libvterm-${PLUMACODE_LIBVTERM_VERSION}.tar.gz
    URL_HASH SHA256=09156f43dd2128bd347cbeebe50d9a571d32c64e0cf18d211197946aff7226e0
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-add)  # its Makefile is not used: download only
FetchContent_MakeAvailable(libvterm)

set(_vterm_sources)
foreach(name encoding keyboard mouse parser pen screen state unicode vterm)
    list(APPEND _vterm_sources "${libvterm_SOURCE_DIR}/src/${name}.c")
endforeach()

add_library(plumacode_vterm STATIC ${_vterm_sources})
target_include_directories(plumacode_vterm PRIVATE "${libvterm_SOURCE_DIR}/src" PUBLIC "${libvterm_SOURCE_DIR}/include")
set_target_properties(plumacode_vterm PROPERTIES POSITION_INDEPENDENT_CODE ON C_STANDARD 99)
if(MSVC)
    target_compile_options(plumacode_vterm PRIVATE /W0)
else()
    target_compile_options(plumacode_vterm PRIVATE -w)  # third-party code: its warnings are not ours
endif()
