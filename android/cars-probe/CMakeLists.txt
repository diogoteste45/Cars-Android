cmake_minimum_required(VERSION 3.24)
project(CARSCarsProbe LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
  message(FATAL_ERROR "Esta sonda exige Android ARM64")
endif()
if(NOT EXISTS "${CARS_GENERATED_DIR}/funcoes_0.cpp")
  message(FATAL_ERROR "Informe CARS_GENERATED_DIR com o Cars recompilado fora do Git")
endif()
file(GLOB generated CONFIGURE_DEPENDS "${CARS_GENERATED_DIR}/funcoes_*.cpp")
set(generated "")
set(CARS_ENABLE_UNICORN ON CACHE BOOL "" FORCE)
add_library(cars_cars_probe SHARED bridge.cpp ${generated}
  "${root}/android/native/software/software_d3d9.cpp"
  "${root}/runtime/guest/run_pe.cpp" "${root}/runtime/guest/hle_win32.cpp"
  "${root}/runtime/guest/hle_d3d9.cpp" "${root}/tools/recompiler/src/pe.cpp")
target_compile_definitions(cars_cars_probe PRIVATE CARS_RUNNER_NO_MAIN CARS_UNICORN_ONLY=1)
target_include_directories(cars_cars_probe PRIVATE "${CARS_GENERATED_DIR}"
  "${root}/runtime/guest" "${root}/runtime/graphics" "${root}/tests/poc/mock"
  "${root}/tools/recompiler/include" "${root}/android/native/software")
target_compile_options(cars_cars_probe PRIVATE -O0 -g0)
target_link_libraries(cars_cars_probe PRIVATE log android)
set_target_properties(cars_cars_probe PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

include("${root}/cmake/SoftFloat.cmake")
cars_enable_softfloat(cars_cars_probe)

include("${root}/cmake/Unicorn.cmake")
cars_enable_unicorn(cars_cars_probe)
