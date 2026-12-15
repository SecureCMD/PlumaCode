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
find_package(Threads REQUIRED)

add_executable(plumacode-agent main.cpp Install.cpp Install.h Operations.cpp Operations.h Output.cpp Output.h RunGit.cpp
                               Terminal.cpp Watcher.cpp Watcher.h)
target_compile_features(plumacode-agent PRIVATE cxx_std_20)
target_link_libraries(plumacode-agent PRIVATE plumashared Threads::Threads)
if(DEFINED PLUMACODE_AGENT_VERSION)
    target_compile_definitions(plumacode-agent PRIVATE PLUMACODE_AGENT_VERSION="${PLUMACODE_AGENT_VERSION}")
endif()
if(NOT MSVC)
    target_compile_options(plumacode-agent PRIVATE -Wall -Wextra -Wpedantic)
endif()

# The protocol tests (agent/test_agent.py), when the project's tests are built.
if(PLUMACODE_BUILD_TESTS)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME agent_protocol COMMAND Python3::Interpreter "${CMAKE_CURRENT_LIST_DIR}/test_agent.py"
                                             "$<TARGET_FILE:plumacode-agent>")
        set_tests_properties(agent_protocol PROPERTIES TIMEOUT 300 PASS_REGULAR_EXPRESSION "PASSED")
    endif()
endif()
