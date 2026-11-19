# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SecureCMD
#
# NF-01 and NF-02 in CI: starts the application with --bench-startup several times and fails if
# the median startup (process creation to first paint) or memory is over its limit.
#
#   cmake -DAPP=<executable> -DFILE=<file to open> -DMAX_STARTUP_MS=200 -DMAX_MEMORY_MIB=60
#         [-DRUNS=5] -P scripts/check-startup.cmake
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

# The median of a list of integers.
function(median out)
    set(values ${ARGN})
    list(SORT values COMPARE NATURAL)
    list(LENGTH values n)
    math(EXPR middle "${n} / 2")
    list(GET values ${middle} value)
    set(${out} ${value} PARENT_SCOPE)
endfunction()

set(startups)
set(memories)
foreach(run RANGE 0 ${RUNS})
    # To files, not pipes: on Windows execute_process waits until no process holds its pipes,
    # and the application leaves one that outlives it (the run hangs even though it is over).
    set(out_file "${CMAKE_CURRENT_BINARY_DIR}/check-startup.out")
    set(err_file "${CMAKE_CURRENT_BINARY_DIR}/check-startup.err")
    execute_process(COMMAND "${APP}" --bench-startup "${FILE}" RESULT_VARIABLE result
                    OUTPUT_FILE "${out_file}" ERROR_FILE "${err_file}" TIMEOUT 60)
    file(READ "${out_file}" output)
    file(READ "${err_file}" errors)
    string(STRIP "${output}" output)
    if(NOT result EQUAL 0 OR NOT output MATCHES "first_paint_ms=([0-9]+)")
        message(FATAL_ERROR "check-startup: the application did not start (${result}):\n${output}\n${errors}")
    endif()
    set(paint ${CMAKE_MATCH_1})
    if(run EQUAL 0)
        message(STATUS "warm-up: ${output}")
        continue()
    endif()
    message(STATUS "run ${run}: ${output}")
    # Before main() (loading the libraries) counts too, where the system says when the process began.
    set(startup ${paint})
    if(output MATCHES "exec_to_main_ms=([0-9]+)")
        math(EXPR startup "${paint} + ${CMAKE_MATCH_1}")
    endif()
    list(APPEND startups ${startup})
    # Memory in tenths of a MiB (CMake's math has only integers); -1 where it is not measured.
    if(output MATCHES "footprint_mib=([0-9]+)\\.([0-9])")
        list(APPEND memories "${CMAKE_MATCH_1}${CMAKE_MATCH_2}")
    endif()
endforeach()

median(startup ${startups})
set(failed FALSE)
message(STATUS "startup: median ${startup} ms of ${startups} (limit ${max_startup} ms = ${MAX_STARTUP_MS} x ${factor})")
if(startup GREATER max_startup)
    message(SEND_ERROR "NF-01: startup takes ${startup} ms, over ${max_startup} ms")
    set(failed TRUE)
endif()
if(memories)
    median(memory ${memories})
    math(EXPR whole "${memory} / 10")
    math(EXPR tenth "${memory} % 10")
    math(EXPR limit "${MAX_MEMORY_MIB} * 10")
    message(STATUS "memory: median ${whole}.${tenth} MiB (limit ${MAX_MEMORY_MIB} MiB)")
    if(memory GREATER limit)
        message(SEND_ERROR "NF-02: the application uses ${whole}.${tenth} MiB, over ${MAX_MEMORY_MIB} MiB")
        set(failed TRUE)
    endif()
else()
    message(SEND_ERROR "NF-02: memory is not measured on this system")
    set(failed TRUE)
endif()
file(REMOVE "${out_file}" "${err_file}")
if(failed)
    message(FATAL_ERROR "check-startup: over the limits")
endif()
