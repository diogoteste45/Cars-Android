cmake_minimum_required(VERSION 3.24)
project(DFDCarsProbe LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
  message(FATAL_ERROR "Esta sonda exige Android ARM64")
endif()
if(NOT EXISTS "${DFD_GENERATED_DIR}/funcoes_0.cpp")
  message(FATAL_ERROR "Informe DFD_GENERATED_DIR com o Cars recompilado fora do Git")
endif()
file(GLOB generated CONFIGURE_DEPENDS "${DFD_GENERATED_DIR}/funcoes_*.cpp")
add_library(dfd_cars_probe SHARED bridge.cpp ${generated}
  "${root}/android/native/software/software_d3d9.cpp"
  "${root}/runtime/guest/run_pe.cpp" "${root}/runtime/guest/hle_win32.cpp"
  "${root}/runtime/guest/hle_d3d9.cpp" "${root}/tools/recompiler/src/pe.cpp")
target_compile_definitions(dfd_cars_probe PRIVATE DFD_RUNNER_NO_MAIN)
target_include_directories(dfd_cars_probe PRIVATE "${DFD_GENERATED_DIR}"
  "${root}/runtime/guest" "${root}/runtime/graphics" "${root}/tests/poc/mock"
  "${root}/tools/recompiler/include" "${root}/android/native/software")
target_compile_options(dfd_cars_probe PRIVATE -O0 -g0)
target_link_libraries(dfd_cars_probe PRIVATE log android)
set_target_properties(dfd_cars_probe PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
