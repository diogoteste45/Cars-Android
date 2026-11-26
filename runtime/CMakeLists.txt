cmake_minimum_required(VERSION 3.24)
project(DFDRecompRuntime LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android)$")
  message(FATAL_ERROR "O backend DXVK Native requer Linux ou Android.")
endif()

set(DFD_DXVK_NATIVE_INCLUDE_DIRS "" CACHE STRING
    "Diretórios dos headers do mesmo DXVK Native que será carregado")
if(NOT DFD_DXVK_NATIVE_INCLUDE_DIRS)
  message(FATAL_ERROR "Informe DFD_DXVK_NATIVE_INCLUDE_DIRS com os headers nativos de D3D9 e Windows.")
endif()

add_library(dfd_dxvk_d3d9 STATIC graphics/dxvk_d3d9.cpp)
target_compile_features(dfd_dxvk_d3d9 PUBLIC cxx_std_20)
set_target_properties(dfd_dxvk_d3d9 PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(dfd_dxvk_d3d9 PUBLIC graphics)
target_include_directories(dfd_dxvk_d3d9 SYSTEM PUBLIC ${DFD_DXVK_NATIVE_INCLUDE_DIRS})
target_link_libraries(dfd_dxvk_d3d9 PRIVATE ${CMAKE_DL_LIBS})

if(NOT ANDROID)
  add_executable(dfd_dxvk_probe graphics/d3d9_probe.cpp)
  target_link_libraries(dfd_dxvk_probe PRIVATE dfd_dxvk_d3d9)
endif()
