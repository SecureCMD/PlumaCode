# plumacode-agent: the remote side of "open a folder over SSH" (phase 7). Plain C++20 and POSIX,
# no Qt, with the shared core (src/shared) and PCRE2. Release builds for servers are static and
# made with zig (scripts/build-agent.sh); this target is the native build for development and
# tests.
cmake_minimum_required(VERSION 3.21)
if(NOT PROJECT_NAME)
    project(plumacode-agent LANGUAGES C CXX)
endif()
if(NOT TARGET plumashared)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../src/shared" shared)
endif()

add_executable(plumacode-agent agent.cpp)
target_compile_features(plumacode-agent PRIVATE cxx_std_20)
target_link_libraries(plumacode-agent PRIVATE plumashared)
if(DEFINED PLUMACODE_AGENT_VERSION)
    target_compile_definitions(plumacode-agent PRIVATE PLUMACODE_AGENT_VERSION="${PLUMACODE_AGENT_VERSION}")
endif()
