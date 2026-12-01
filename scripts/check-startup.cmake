# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SECURE CODE METADYNAMICS SL
#
# NF-01 and NF-02 in CI: starts the application with --bench-startup several times and fails if
# the median startup (process creation to first paint) or memory is over its limit.
#
#   cmake -DAPP=<executable> -DFILE=<file to open> -DMAX_STARTUP_MS=200 -DMAX_MEMORY_MIB=60
#         [-DMAX_MARKDOWN_EXTRA_MIB=30] [-DRUNS=5] -P scripts/check-startup.cmake
#
# With MAX_MARKDOWN_EXTRA_MIB, MD-NF-5 too: a 1 MiB Markdown document in the live preview may
# take at most that much more memory than a small one. Both are made of the repository's own
# documents (README.md, CHANGELOG.md, THIRD_PARTY_LICENSES.md), so that the text is real prose,
# lists, tables and code, with lines of a normal length.
#
# PLUMAMD_BENCH_FACTOR (as for the other timing tests) multiplies the startup limit on CI machines
# slower than the reference ones; memory does not depend on the machine's speed and is not scaled.
# One warm-up run comes first: a cold start (the first after a build or an install) reads
# everything from disk and says more about the runner than about the application.

cmake_minimum_required(VERSION 3.21)

foreach(var APP FILE MAX_STARTUP_MS MAX_MEMORY_MIB)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "check-startup: ${var} is required")
    endif()
endforeach()
if(NOT DEFINED RUNS)
    set(RUNS 5)
endif()
set(factor 1)
if(DEFINED ENV{PLUMAMD_BENCH_FACTOR} AND NOT "$ENV{PLUMAMD_BENCH_FACTOR}" STREQUAL "")
    set(factor "$ENV{PLUMAMD_BENCH_FACTOR}")
endif()
math(EXPR max_startup "${MAX_STARTUP_MS} * ${factor}")
set(work "${CMAKE_CURRENT_BINARY_DIR}/check-startup")
file(MAKE_DIRECTORY "${work}")

# The median of a list of integers.
function(median out)
    set(values ${ARGN})
    list(SORT values COMPARE NATURAL)
    list(LENGTH values n)
    math(EXPR middle "${n} / 2")
    list(GET values ${middle} value)
    set(${out} ${value} PARENT_SCOPE)
endfunction()

# Tenths of a MiB as text.
function(mib out tenths)
    math(EXPR whole "${tenths} / 10")
    math(EXPR tenth "${tenths} % 10")
    set(${out} "${whole}.${tenth}" PARENT_SCOPE)
endfunction()

# Starts the application with `file` once to warm up and RUNS times more. Sets <prefix>_startup
# (median ms, process creation to first paint) and <prefix>_memory (median, tenths of a MiB;
# empty where the system does not measure it).
function(measure prefix file)
    set(startups)
    set(memories)
    foreach(run RANGE 0 ${RUNS})
        # To files: they are read even if a process started by the application still holds them.
        execute_process(COMMAND "${APP}" --bench-startup "${file}" RESULT_VARIABLE result
                        OUTPUT_FILE "${work}/out" ERROR_FILE "${work}/err" TIMEOUT 60)
        file(READ "${work}/out" output)
        file(READ "${work}/err" errors)
        string(STRIP "${output}" output)
        if(NOT result EQUAL 0 OR NOT output MATCHES "first_paint_ms=([0-9]+)")
            message(FATAL_ERROR "check-startup: the application did not start (${result}):\n${output}\n${errors}")
        endif()
        set(paint ${CMAKE_MATCH_1})
        if(run EQUAL 0)
            message(STATUS "${prefix}, warm-up: ${output}")
            continue()
        endif()
        message(STATUS "${prefix}, run ${run}: ${output}")
        # Before main() (loading the libraries) counts too, where the system says when it began.
        set(startup ${paint})
        if(output MATCHES "exec_to_main_ms=([0-9]+)")
            math(EXPR startup "${paint} + ${CMAKE_MATCH_1}")
        endif()
        list(APPEND startups ${startup})
        # Tenths of a MiB (CMake's math has only integers); -1 where it is not measured.
        if(output MATCHES "footprint_mib=([0-9]+)\\.([0-9])")
            list(APPEND memories "${CMAKE_MATCH_1}${CMAKE_MATCH_2}")
        endif()
    endforeach()
    median(startup ${startups})
    set(${prefix}_startup ${startup} PARENT_SCOPE)
    set(${prefix}_memory "" PARENT_SCOPE)
    if(memories)
        median(memory ${memories})
        set(${prefix}_memory ${memory} PARENT_SCOPE)
    endif()
endfunction()

set(failed FALSE)
measure(file "${FILE}")
message(STATUS "startup: median ${file_startup} ms (limit ${max_startup} ms = ${MAX_STARTUP_MS} x ${factor})")
if(file_startup GREATER max_startup)
    message(SEND_ERROR "NF-01: startup takes ${file_startup} ms, over ${max_startup} ms")
    set(failed TRUE)
endif()
if(NOT file_memory STREQUAL "")
    mib(text ${file_memory})
    math(EXPR limit "${MAX_MEMORY_MIB} * 10")
    message(STATUS "memory: median ${text} MiB (limit ${MAX_MEMORY_MIB} MiB)")
    if(file_memory GREATER limit)
        message(SEND_ERROR "NF-02: the application uses ${text} MiB, over ${MAX_MEMORY_MIB} MiB")
        set(failed TRUE)
    endif()
else()
    message(SEND_ERROR "NF-02: memory is not measured on this system")
    set(failed TRUE)
endif()

if(DEFINED MAX_MARKDOWN_EXTRA_MIB)
    get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
    set(source "")
    foreach(name README.md CHANGELOG.md THIRD_PARTY_LICENSES.md)
        file(READ "${root}/${name}" text)
        string(APPEND source "${text}\n\n")
    endforeach()
    string(LENGTH "${source}" length)
    if(length EQUAL 0)
        message(FATAL_ERROR "check-startup: no Markdown to measure with")
    endif()
    set(large "")
    string(LENGTH "${large}" size)
    while(size LESS 1048576)
        string(APPEND large "${source}")
        string(LENGTH "${large}" size)
    endwhile()
    string(SUBSTRING "${large}" 0 1048576 large)
    string(SUBSTRING "${source}" 0 3000 small)
    file(WRITE "${work}/large.md" "${large}")
    file(WRITE "${work}/small.md" "${small}")
    measure(small "${work}/small.md")
    measure(large "${work}/large.md")
    if(small_memory STREQUAL "" OR large_memory STREQUAL "")
        message(SEND_ERROR "MD-NF-5: memory is not measured on this system")
        set(failed TRUE)
    else()
        math(EXPR extra "${large_memory} - ${small_memory}")
        math(EXPR limit "${MAX_MARKDOWN_EXTRA_MIB} * 10")
        mib(extra_text ${extra})
        mib(small_text ${small_memory})
        mib(large_text ${large_memory})
        message(STATUS "Markdown: 1 MiB document ${large_text} MiB, small one ${small_text} MiB: "
                       "${extra_text} MiB more (limit ${MAX_MARKDOWN_EXTRA_MIB} MiB)")
        if(extra GREATER limit)
            message(SEND_ERROR "MD-NF-5: a 1 MiB Markdown document takes ${extra_text} MiB more than a small one, over ${MAX_MARKDOWN_EXTRA_MIB} MiB")
            set(failed TRUE)
        endif()
    endif()
endif()

file(REMOVE_RECURSE "${work}")
if(failed)
    message(FATAL_ERROR "check-startup: over the limits")
endif()
