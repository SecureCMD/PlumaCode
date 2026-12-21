# Third-party sources: Scintilla (editing engine) and Lexilla (lexers).
# Downloaded from the official release tarballs and verified by SHA-256: from scintilla.org,
# or SourceForge's copy of the same files when scintilla.org does not answer (CI saw it time out).
# Both are distributed under the Scintilla license (permissive, HPND-style).

include(FetchContent)

set(PLUMACODE_SCINTILLA_VERSION 569)   # 5.6.9
set(PLUMACODE_SCINTILLA_DOTTED 5.6.9)
set(PLUMACODE_LEXILLA_VERSION 555)     # 5.5.5
set(PLUMACODE_LEXILLA_DOTTED 5.5.5)

FetchContent_Declare(scintilla
    URL https://www.scintilla.org/scintilla${PLUMACODE_SCINTILLA_VERSION}.tgz
        https://downloads.sourceforge.net/project/scintilla/scintilla/${PLUMACODE_SCINTILLA_DOTTED}/scintilla${PLUMACODE_SCINTILLA_VERSION}.tgz
    TIMEOUT 120
    URL_HASH SHA256=1622546ce1d3804b589292f1adae98ad1d87fa8c43bb401edc098adae12dcacb
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-add)          # no CMakeLists upstream: download only

FetchContent_Declare(lexilla
    URL https://www.scintilla.org/lexilla${PLUMACODE_LEXILLA_VERSION}.tgz
        https://downloads.sourceforge.net/project/scintilla/lexilla/${PLUMACODE_LEXILLA_DOTTED}/lexilla${PLUMACODE_LEXILLA_VERSION}.tgz
    TIMEOUT 120
    URL_HASH SHA256=fa4093ad5c48acf49a6f3eca1b75143a5c824ef1a6f5b0ee59e8c3d6a970f229
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-add)

FetchContent_MakeAvailable(scintilla lexilla)

# --- Scintilla core + Qt platform layer (ScintillaEditBase) -----------------

file(GLOB SCINTILLA_CORE_SOURCES CONFIGURE_DEPENDS "${scintilla_SOURCE_DIR}/src/*.cxx")
set(SCINTILLA_QT_DIR "${scintilla_SOURCE_DIR}/qt/ScintillaEditBase")

add_library(scintilla_qt STATIC
    ${SCINTILLA_CORE_SOURCES}
    "${SCINTILLA_QT_DIR}/PlatQt.cpp"
    "${SCINTILLA_QT_DIR}/ScintillaQt.cpp"
    "${SCINTILLA_QT_DIR}/ScintillaEditBase.cpp"
    "${SCINTILLA_QT_DIR}/ScintillaQt.h"          # listed so AUTOMOC sees Q_OBJECT
    "${SCINTILLA_QT_DIR}/ScintillaEditBase.h")

set_target_properties(scintilla_qt PROPERTIES AUTOMOC ON)
# ScintillaEditBase.h includes internal headers (Debugging.h, Geometry.h…), so src/ is public too.
target_include_directories(scintilla_qt
    PUBLIC "${scintilla_SOURCE_DIR}/include" "${scintilla_SOURCE_DIR}/src" "${SCINTILLA_QT_DIR}")
# Static library: no dllexport/dllimport decoration.
target_compile_definitions(scintilla_qt
    PUBLIC  SCINTILLA_QT=1 EXPORT_IMPORT_API=
    PRIVATE $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:NDEBUG=1>)
target_link_libraries(scintilla_qt PUBLIC Qt6::Widgets Qt6::Core5Compat)

# --- Lexilla (all lexers, linked statically) ---------------------------------

file(GLOB LEXILLA_SOURCES CONFIGURE_DEPENDS
    "${lexilla_SOURCE_DIR}/src/Lexilla.cxx"
    "${lexilla_SOURCE_DIR}/lexlib/*.cxx"
    "${lexilla_SOURCE_DIR}/lexers/*.cxx")

add_library(lexilla STATIC ${LEXILLA_SOURCES})
target_include_directories(lexilla
    PUBLIC  "${lexilla_SOURCE_DIR}/include"
    PRIVATE "${lexilla_SOURCE_DIR}/lexlib" "${scintilla_SOURCE_DIR}/include")
target_compile_definitions(lexilla PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:_CRT_SECURE_NO_DEPRECATE=1>
    $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:NDEBUG=1>)

# Third-party code is not ours to lint or warn about.
foreach(tgt scintilla_qt lexilla)
    set_target_properties(${tgt} PROPERTIES CXX_CLANG_TIDY "" SYSTEM ON)
endforeach()
