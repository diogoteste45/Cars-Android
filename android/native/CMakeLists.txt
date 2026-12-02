cmake_minimum_required(VERSION 3.24)
project(CarsRecompAndroid LANGUAGES C CXX)
if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
  message(FATAL_ERROR "Configure com Android NDK e ANDROID_ABI=arm64-v8a")
endif()
set(CARS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT EXISTS "${CARS_GENERATED_DIR}/funcoes_0.cpp" OR NOT EXISTS "${CARS_DXVK_SOURCE}/meson.build")
  message(FATAL_ERROR "Informe o caminho do C++ gerado e dos fontes do DXVK")
endif()
add_library(cars_android SHARED
  bridge.cpp
  vulkan_diagnostics.cpp
  "${CARS_ROOT}/runtime/graphics/dxvk_d3d9.cpp"
  "${CARS_ROOT}/runtime/guest/run_pe.cpp"
  "${CARS_ROOT}/runtime/guest/hle_win32.cpp"
  "${CARS_ROOT}/runtime/guest/hle_d3d9.cpp"
  "${CARS_ROOT}/tools/recompiler/src/pe.cpp"
  "${CARS_GENERATED_DIR}/funcoes_0.cpp")
target_compile_features(cars_android PRIVATE cxx_std_20)
target_include_directories(cars_android PRIVATE
  "${CARS_ROOT}/runtime/graphics" "${CARS_ROOT}/runtime/guest"
  "${CARS_ROOT}/tools/recompiler/include" "${CARS_GENERATED_DIR}")
target_include_directories(cars_android SYSTEM PRIVATE
  "${CARS_DXVK_SOURCE}/include/native/windows" "${CARS_DXVK_SOURCE}/include/native/directx")
target_link_libraries(cars_android PRIVATE android log dl)

include("${CARS_ROOT}/cmake/SoftFloat.cmake")
cars_enable_softfloat(cars_android)
add_subdirectory(software)
