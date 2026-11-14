# The shared core: plain C++20, no Qt. Built into the application (through plumacore) and
# into plumacode-agent, so a folder on a server is filtered and searched as a local one.
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/Pcre2.cmake")

add_library(plumashared STATIC
    Bootstrap.cpp
    Bootstrap.h
    GitIgnore.cpp
    GitIgnore.h
    ListFiles.cpp
    ListFiles.h
    PathFilter.cpp
    PathFilter.h
    Protocol.h
    Search.cpp
    Search.h)
target_compile_features(plumashared PUBLIC cxx_std_20)
target_include_directories(plumashared PUBLIC "${CMAKE_CURRENT_LIST_DIR}/..")
target_link_libraries(plumashared PRIVATE plumacode_pcre2)
set_target_properties(plumashared PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(plumashared PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(plumashared PRIVATE -Wall -Wextra -Wpedantic)
endif()
