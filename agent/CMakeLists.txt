# plumacode-agent: the remote side of "open a folder over SSH" (phase 7). Plain C++20 and POSIX,
# no Qt. Release builds for servers are static (scripts/build-agent.sh); this target is the
# native build for development and tests.
cmake_minimum_required(VERSION 3.21)
if(NOT PROJECT_NAME)
    project(plumacode-agent LANGUAGES CXX)
endif()

add_executable(plumacode-agent agent.cpp)
target_compile_features(plumacode-agent PRIVATE cxx_std_20)
if(DEFINED PLUMACODE_AGENT_VERSION)
    target_compile_definitions(plumacode-agent PRIVATE PLUMACODE_AGENT_VERSION="${PLUMACODE_AGENT_VERSION}")
endif()
