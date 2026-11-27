cmake_minimum_required(VERSION 3.24)
project(DFDSoftware LANGUAGES CXX)
set(DFD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
if(NOT EXISTS "${DFD_GENERATED_DIR}/funcoes_0.cpp")
  message(FATAL_ERROR "Informe DFD_GENERATED_DIR com a fixture recompilada")
endif()

set(sources
  software_d3d9.cpp
  "${DFD_ROOT}/runtime/guest/run_pe.cpp"
  "${DFD_ROOT}/runtime/guest/hle_win32.cpp"
  "${DFD_ROOT}/runtime/guest/hle_d3d9.cpp"
  "${DFD_ROOT}/tools/recompiler/src/pe.cpp"
  "${DFD_GENERATED_DIR}/funcoes_0.cpp"
)
if(ANDROID)
  add_library(dfd_software SHARED bridge.cpp ${sources})
  target_link_libraries(dfd_software PRIVATE android log)
  set_target_properties(dfd_software PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
else()
  add_executable(dfd_software "${DFD_ROOT}/tests/poc/software_run.cpp" ${sources})
endif()
target_compile_definitions(dfd_software PRIVATE DFD_RUNNER_NO_MAIN)
target_compile_features(dfd_software PRIVATE cxx_std_20)
target_include_directories(dfd_software PRIVATE
  "." "${DFD_ROOT}/tests/poc/mock" "${DFD_ROOT}/runtime/guest" "${DFD_ROOT}/runtime/graphics"
  "${DFD_ROOT}/tools/recompiler/include" "${DFD_GENERATED_DIR}")
