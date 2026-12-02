#!/usr/bin/env bash
# Build-only Unicorn collector. Run locally; no game files in CI or SDK.
set -euo pipefail
root=$(cd "$(dirname "$0")" && pwd)
exe=$(realpath "$1")
out=$(realpath -m "$2")
if [[ "${GITHUB_ACTIONS:-}" == true ]]; then echo "Real-game coverage must run locally" >&2; exit 2; fi
mkdir -p "$out/gen"
"$root/carsrecomp" --emit "$exe" "$root/configs/cars-bringup.toml" "$out/report.json" "$out/gen"
cxx=${CXX:-clang++}
ulib=$(find "$root/unicorn/usr/lib" -name 'libunicorn.so.2*' -type f -print -quit)
test -n "$ulib"
"$cxx" -std=c++20 -O1 -g0 -DCARS_HAS_UNICORN=1 -DCARS_UNICORN_ONLY=1 \
  -I"$out/gen" -I"$root/runtime/guest" -I"$root/runtime/graphics" -I"$root/tools/recompiler/include" \
  -isystem "$root/dxvk/usr/include/dxvk" -isystem "$root/sdl/usr/include" -isystem "$root/sdl/usr/include/SDL2" \
  -isystem "$root/sdl/usr/include/x86_64-linux-gnu" -isystem "$root/unicorn/usr/include" \
  "$root"/runtime/guest/{run_pe,hle_win32,hle_d3d9,window_sdl2}.cpp \
  "$root/runtime/graphics/dxvk_d3d9.cpp" "$root/tools/recompiler/src/pe.cpp" \
  "$ulib" -Wl,-rpath,"$(dirname "$ulib")" -pthread -ldl -l:libSDL2-2.0.so.0 -o "$out/cars-coverage"
cd "$(dirname "$exe")"
timeout --signal=TERM --kill-after=5s 600s env CARS_COVERAGE="$out/cobertura.tsv" CARS_EQ_TRACE="$out/unicorn-trace.tsv" \
  "$out/cars-coverage" "$exe" "$root/dxvk/usr/lib/libdxvk_d3d9.so" 2>&1 | tee "$out/coverage.log"
