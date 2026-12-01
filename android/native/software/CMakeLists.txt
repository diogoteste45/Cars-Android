cmake_minimum_required(VERSION 3.24)
project(CARSSoftware LANGUAGES C CXX)
set(CARS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
if(NOT EXISTS "${CARS_GENERATED_DIR}/funcoes_0.cpp")
  message(FATAL_ERROR "Informe CARS_GENERATED_DIR com a fixture recompilada")
endif()

set(sources
  software_d3d9.cpp
  "${CARS_ROOT}/runtime/guest/run_pe.cpp"
  "${CARS_ROOT}/runtime/guest/hle_win32.cpp"
  "${CARS_ROOT}/runtime/guest/hle_d3d9.cpp"
  "${CARS_ROOT}/tools/recompiler/src/pe.cpp"
  "${CARS_GENERATED_DIR}/funcoes_0.cpp"
)
if(ANDROID)
  add_library(cars_software SHARED bridge.cpp ${sources})
  target_link_libraries(cars_software PRIVATE android log)
  set_target_properties(cars_software PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
else()
  add_executable(cars_software "${CARS_ROOT}/tests/poc/software_run.cpp" ${sources})
endif()
target_compile_definitions(cars_software PRIVATE CARS_RUNNER_NO_MAIN)
target_compile_features(cars_software PRIVATE cxx_std_20)
target_include_directories(cars_software PRIVATE
  "." "${CARS_ROOT}/tests/poc/mock" "${CARS_ROOT}/runtime/guest" "${CARS_ROOT}/runtime/graphics"
  "${CARS_ROOT}/tools/recompiler/include" "${CARS_GENERATED_DIR}")

include("${CARS_ROOT}/cmake/SoftFloat.cmake")
cars_enable_softfloat(cars_software)
