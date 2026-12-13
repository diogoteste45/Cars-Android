#!/usr/bin/env bash
# Local-only build. No git push, release, artifact upload or telemetry.
set -euo pipefail
umask 077
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
usage(){ cat <<'EOF'
Usage: bash tools/build-apk-local.sh [--synthetic | --exe PATH --coverage TSV --config TOML] --out DIR --ndk DIR --build-tools DIR --android-jar FILE --graphics-sdk DIR [--writes-audit TSV [--dynamic-generations TSV]] [--native-toolchain FILE] [--ecj FILE] [--legacy-dxvk FILE --legacy-license FILE]
All game files and output must be outside the checkout.
ARM64 hosts require a native ARM64-host NDK r28 and native Android build-tools.
Graphics SDK is the extracted open-source graphics-sdk directory.
EOF
}
synthetic=0; exe=; coverage=; config=; out=; ndk=; bt=; jar=; sdk=; extra=()
while (($#)); do
 case "$1" in
 --help|-h) usage; exit 0;;
 --synthetic) synthetic=1;shift;;
 --exe|--coverage|--config|--out|--ndk|--build-tools|--android-jar|--graphics-sdk)
  (($#>=2))||{ usage;exit 2; }
  case "$1" in --exe)exe="$2";;--coverage)coverage="$2";;--config)config="$2";;--out)out="$2";;--ndk)ndk="$2";;--build-tools)bt="$2";;--android-jar)jar="$2";;--graphics-sdk)sdk="$2";;esac
  shift 2;;
 --writes-audit|--dynamic-generations|--native-toolchain|--ecj|--legacy-dxvk|--legacy-license) (($#>=2))||exit 2;extra+=("$1" "$2");shift 2;;
 *) echo "Unknown argument: $1" >&2;usage;exit 2;;
 esac
done
for tool in python3 cmake ninja ccache java keytool;do command -v "$tool" >/dev/null||{ echo "Missing $tool" >&2;exit 2; };done
[[ -n "$out" && -d "$ndk" && -d "$bt" && -f "$jar" && -d "$sdk" ]]||{ usage;exit 2; }
out="$(realpath -m "$out")"
outside(){ local p; p="$(realpath -m "$1")"; [[ "$p" != "$root" && "$p" != "$root/"* ]]||{ echo "Private path inside Git checkout: $p" >&2;exit 2; }; }
outside "$out"
if ((synthetic));then
 [[ -z "$exe" && -z "$coverage" && -z "$config" ]]||{ echo "Synthetic mode accepts no external PE or coverage" >&2;exit 2; }
else
 [[ "${GITHUB_ACTIONS:-}" != true ]]||{ echo "Real game prohibited in Actions" >&2;exit 2; }
 [[ -f "$exe" && -f "$coverage" && -f "$config" ]]||{ usage;exit 2; }
 outside "$exe";outside "$coverage";outside "$config"
 echo "346830f5a837ba8e46657f5dc3625ed1555c8656f7ea3020123923c720f114e2  $exe" | sha256sum -c
fi
mkdir -p "$out"
export CMAKE_BUILD_PARALLEL_LEVEL=1
export CARS_AOT_UNIT_BYTES="${CARS_AOT_UNIT_BYTES:-2000000}"
export CCACHE_DIR="$out/ccache"
export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-2G}"
export CCACHE_COMPILERCHECK=content
[[ -f "$root/third_party/zydis/CMakeLists.txt" && -f "$root/third_party/tomlplusplus/CMakeLists.txt" ]]||{ echo "Run git submodule update --init --recursive first (source only)" >&2;exit 2; }
cmake -S "$root" -B "$out/host" -G Ninja -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER_LAUNCHER="$(command -v ccache)" -DCMAKE_CXX_COMPILER_LAUNCHER="$(command -v ccache)"
cmake --build "$out/host" --target carsrecomp --parallel 1
private=()
if ((synthetic));then
 exe="$out/fixture.exe"
 python3 "$root/tests/poc/make_pe.py" --triangle --frames 1 "$exe"
else
 private=(--private-game --coverage "$coverage" --config "$config")
fi
python3 "$root/android/cars-probe/build.py" --aot --low-memory --jobs 1 --ccache "$(command -v ccache)" --exe "$exe" --recompiler "$out/host/carsrecomp" --ndk "$ndk" --build-tools "$bt" --android-jar "$jar" --out "$out/apk" --dxvk-source "$sdk/dxvk" --graphics-payload "$sdk/payload" --graphics-assets "$sdk/assets" --ffmpeg-dir "$sdk/ffmpeg" "${private[@]}" "${extra[@]}"
test -s "$out/apk/CarsRecomp-AOT-ARM64.apk"
printf 'Local APK: %s\n' "$out/apk/CarsRecomp-AOT-ARM64.apk"
