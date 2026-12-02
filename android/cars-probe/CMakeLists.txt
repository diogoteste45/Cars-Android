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
if(NOT generated OR CARS_ENABLE_UNICORN OR CARS_UNICORN_ONLY OR CARS_UNICORN_SOURCE)
  message(FATAL_ERROR "Only AOT builds with generated ARM64 code are supported")
endif()
set(CARS_ENABLE_UNICORN OFF CACHE BOOL "" FORCE)
if(NOT EXISTS "${CARS_DXVK_SOURCE}/include/native/directx/d3d9.h")
  message(FATAL_ERROR "DXVK Native headers required")
endif()
add_library(cars_cars_probe SHARED bridge.cpp ${generated}
  "${root}/runtime/graphics/dxvk_d3d9.cpp"
  "${root}/android/native/vulkan_diagnostics.cpp"
  "${root}/runtime/guest/run_pe.cpp" "${root}/runtime/guest/hle_win32.cpp"
  "${root}/runtime/guest/hle_d3d9.cpp" "${root}/tools/recompiler/src/pe.cpp")
target_compile_definitions(cars_cars_probe PRIVATE CARS_RUNNER_NO_MAIN)
target_compile_definitions(cars_cars_probe PRIVATE CARS_AOT_ONLY=1)
target_include_directories(cars_cars_probe PRIVATE "${CARS_GENERATED_DIR}"
  "${root}/runtime/guest" "${root}/runtime/graphics"
  "${root}/tools/recompiler/include" "${root}/android/native")
target_include_directories(cars_cars_probe SYSTEM PRIVATE "${CARS_DXVK_SOURCE}/include/native/windows" "${CARS_DXVK_SOURCE}/include/native/directx")
target_compile_definitions(cars_cars_probe PRIVATE CARS_REAL_D3D9=1 CARS_ANDROID_AUDIO=1)
target_compile_options(cars_cars_probe PRIVATE -O2 -g0)
target_link_libraries(cars_cars_probe PRIVATE log android dl aaudio)
set_target_properties(cars_cars_probe PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

include("${root}/cmake/SoftFloat.cmake")
cars_enable_softfloat(cars_cars_probe)


set(CARS_FFMPEG_DIR "" CACHE PATH "Native ARM64 LGPL FFmpeg install prefix")
if(CARS_FFMPEG_DIR)
  foreach(lib avformat avcodec swscale swresample avutil)
    if(NOT EXISTS "${CARS_FFMPEG_DIR}/lib/lib${lib}.so")
      message(FATAL_ERROR "Missing native FFmpeg library: ${lib}")
    endif()
    target_link_libraries(cars_cars_probe PRIVATE "${CARS_FFMPEG_DIR}/lib/lib${lib}.so")
  endforeach()
  target_include_directories(cars_cars_probe SYSTEM PRIVATE "${CARS_FFMPEG_DIR}/include")
  target_compile_definitions(cars_cars_probe PRIVATE CARS_BINK_FFMPEG=1)
endif()
