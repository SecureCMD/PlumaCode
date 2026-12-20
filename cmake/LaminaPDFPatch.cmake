# Run in LaminaPDF's source folder once downloaded (PATCH_COMMAND of cmake/LaminaPDF.cmake).
#
# A universal macOS build (CMAKE_OSX_ARCHITECTURES "arm64;x86_64"): LaminaPDF 0.5.0 passes the list
# to libjpeg-turbo's external project, which refuses more than one architecture (it has assembly
# code), and the list was split at ";" on the way anyway, so it came out arm64 only and the x86_64
# link failed. With several architectures, libjpeg-turbo is built once for each and the archives are
# joined with lipo. Reported upstream; drop this once LaminaPDF does it itself.

set(file "cmake/Dependencies.cmake")
file(READ "${file}" text)
string(FIND "${text}" "_tj_per_arch" done)
if(NOT done LESS 0)
    return()  # already patched
endif()

string(FIND "${text}" "ExternalProject_Add(libjpeg_turbo_ext\n" start)
string(FIND "${text}" "BUILD_BYPRODUCTS \${_tj_lib})" end)
if(start LESS 0 OR end LESS 0)
    message(FATAL_ERROR "LaminaPDF patch: libjpeg-turbo's ExternalProject_Add was not found")
endif()
string(LENGTH "BUILD_BYPRODUCTS \${_tj_lib})" tail)
math(EXPR length "${end} + ${tail} - ${start}")
string(SUBSTRING "${text}" ${start} ${length} single)

# The same project for one architecture, in a folder of its own.
set(one "${single}")
string(REPLACE "ExternalProject_Add(libjpeg_turbo_ext\n" "ExternalProject_Add(libjpeg_turbo_ext_\${_tj_arch}\n" one "${one}")
string(REPLACE "-DCMAKE_INSTALL_PREFIX=\${_tj_prefix}" "-DCMAKE_INSTALL_PREFIX=\${_tj_part}" one "${one}")
string(REPLACE "\${_tj_args}" "\${_tj_arch_args} -DCMAKE_OSX_ARCHITECTURES=\${_tj_arch} -DCMAKE_SYSTEM_PROCESSOR=\${_tj_arch}" one "${one}")
string(REPLACE "BUILD_BYPRODUCTS \${_tj_lib})" "BUILD_BYPRODUCTS \${_tj_part}/lib/libturbojpeg.a)" one "${one}")

set(replacement "list(LENGTH CMAKE_OSX_ARCHITECTURES _tj_per_arch)
if(APPLE AND _tj_per_arch GREATER 1)
  set(_tj_arch_args \${_tj_args})
  list(FILTER _tj_arch_args EXCLUDE REGEX \"^-DCMAKE_OSX_ARCHITECTURES=\")
  set(_tj_parts)
  set(_tj_targets)
  foreach(_tj_arch \${CMAKE_OSX_ARCHITECTURES})
    set(_tj_part \${CMAKE_BINARY_DIR}/libjpeg-turbo-\${_tj_arch})
    ${one}
    list(APPEND _tj_parts \${_tj_part}/lib/libturbojpeg.a)
    list(APPEND _tj_targets libjpeg_turbo_ext_\${_tj_arch})
  endforeach()
  list(GET CMAKE_OSX_ARCHITECTURES 0 _tj_first)
  add_custom_command(OUTPUT \${_tj_lib}
    COMMAND \${CMAKE_COMMAND} -E make_directory \${_tj_prefix}/lib
    COMMAND lipo -create \${_tj_parts} -output \${_tj_lib}
    COMMAND \${CMAKE_COMMAND} -E copy_directory \${CMAKE_BINARY_DIR}/libjpeg-turbo-\${_tj_first}/include \${_tj_prefix}/include
    DEPENDS \${_tj_targets} \${_tj_parts})
  add_custom_target(libjpeg_turbo_ext DEPENDS \${_tj_lib})
else()
${single}
endif()")

string(REPLACE "${single}" "${replacement}" text "${text}")
file(WRITE "${file}" "${text}")
