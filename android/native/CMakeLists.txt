cmake_minimum_required(VERSION 3.24)
project(DFDRecompAndroid LANGUAGES CXX)
if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
  message(FATAL_ERROR "Configure com Android NDK e ANDROID_ABI=arm64-v8a")
endif()
set(DFD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT EXISTS "${DFD_GENERATED_DIR}/funcoes_0.cpp" OR NOT EXISTS "${DFD_DXVK_SOURCE}/meson.build")
  message(FATAL_ERROR "Informe o caminho do C++ gerado e dos fontes do DXVK")
endif()
add_library(dfd_android SHARED
  bridge.cpp
  vulkan_diagnostics.cpp
  "${DFD_ROOT}/runtime/graphics/dxvk_d3d9.cpp"
  "${DFD_ROOT}/runtime/guest/run_pe.cpp"
  "${DFD_ROOT}/runtime/guest/hle_win32.cpp"
  "${DFD_ROOT}/runtime/guest/hle_d3d9.cpp"
  "${DFD_ROOT}/tools/recompiler/src/pe.cpp"
  "${DFD_GENERATED_DIR}/funcoes_0.cpp")
target_compile_features(dfd_android PRIVATE cxx_std_20)
target_include_directories(dfd_android PRIVATE
  "${DFD_ROOT}/runtime/graphics" "${DFD_ROOT}/runtime/guest"
  "${DFD_ROOT}/tools/recompiler/include" "${DFD_GENERATED_DIR}")
target_include_directories(dfd_android SYSTEM PRIVATE
  "${DFD_DXVK_SOURCE}/include/native/windows" "${DFD_DXVK_SOURCE}/include/native/directx")
target_link_libraries(dfd_android PRIVATE android log dl)

add_subdirectory(software)
