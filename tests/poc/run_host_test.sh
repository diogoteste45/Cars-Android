#!/bin/sh
# Verificações que não precisam de Zydis, DXVK, SDL2 nem GPU. Rode na raiz do repositório.
set -e
mkdir -p build-poc/mock-test/gen
python3 tests/poc/extract_header.py tools/recompiler/src/codegen.cpp build-poc/mock-test/gen/cars_runtime.hpp
python3 tests/poc/make_pe.py build-poc/mock-test/cars_d3d9_poc.exe
g++ -std=c++20 -Wall -Wextra -Itools/recompiler/include tests/poc/pe_dump.cpp tools/recompiler/src/pe.cpp -o build-poc/mock-test/pe_dump
./build-poc/mock-test/pe_dump build-poc/mock-test/cars_d3d9_poc.exe
python3 tests/poc/trace_pe.py build-poc/mock-test/cars_d3d9_poc.exe
g++ -std=c++20 -Wall -Wextra -Wno-delete-non-virtual-dtor -g -O1 -fsanitize=address,undefined \
  -Ibuild-poc/mock-test/gen -Iruntime/guest -Itests/poc/mock \
  tests/poc/test_hle_d3d9.cpp runtime/guest/hle_d3d9.cpp runtime/guest/hle_win32.cpp -o build-poc/mock-test/test_hle
./build-poc/mock-test/test_hle
