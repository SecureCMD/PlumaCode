# libFuzzer targets, one per family of parsers. The whole build is instrumented by the "fuzz"
# preset (-fsanitize=fuzzer-no-link,address,undefined); these add libFuzzer's main.
#   cmake --preset fuzz && cmake --build --preset fuzz
#   build/fuzz/tests/fuzz/fuzz_math -max_total_time=600 corpus/math
function(plumacode_add_fuzzer name)
    add_executable(${name} ${name}.cpp FuzzInput.h)
    target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${name} PRIVATE ${ARGN})
    target_link_options(${name} PRIVATE -fsanitize=fuzzer)
endfunction()

plumacode_add_fuzzer(fuzz_math plumacore)
plumacode_add_fuzzer(fuzz_markdown plumamd)
plumacode_add_fuzzer(fuzz_jsonc plumacore)
plumacode_add_fuzzer(fuzz_jsonformat plumacore)
plumacode_add_fuzzer(fuzz_hex plumacodecs)
plumacode_add_fuzzer(fuzz_files plumacodecs)
plumacode_add_fuzzer(fuzz_git plumacore)
plumacode_add_fuzzer(fuzz_text plumacore)
# The application's widgets: a PDF in its tab, and a window used at random.
plumacode_add_fuzzer(fuzz_pdf plumaapp)
plumacode_add_fuzzer(fuzz_window plumaapp)
