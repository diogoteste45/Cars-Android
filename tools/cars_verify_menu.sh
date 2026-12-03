#!/usr/bin/env bash
set -euo pipefail
if (( $# != 4 )); then
    echo "Usage: $0 runner executable d3d9 library-workdir" >&2
    exit 2
fi
runner=$1
exe=$2
d3d=$3
work=$4
"$runner" "$exe" "$d3d" >"$work/run.log" 2>&1 &
guest=$!
cleanup() {
    if [[ -n $guest ]]; then
        kill "$guest" 2>/dev/null || true
        wait "$guest" 2>/dev/null || true
    fi
}
trap cleanup EXIT
for ((attempt=0; attempt<45; ++attempt)); do
    sleep 4
    if ! kill -0 "$guest" 2>/dev/null; then
        result=0
        wait "$guest" || result=$?
        guest=
        if (( result == 0 )); then
            echo "Cars exited before the menu was confirmed"
            exit 3
        fi
        exit "$result"
    fi
    if import -window root "$work/menu.png" 2>/dev/null &&
       tesseract "$work/menu.png" "$work/menu" 2>/dev/null &&
       grep -Eiq 'story mode' "$work/menu.txt" &&
       grep -Eiq 'enter' "$work/menu.txt"; then
        echo "[VISUAL] Main menu confirmed: Story Mode and Enter prompt"
        exit 0
    fi
done
echo "[VISUAL] Main menu not detected within the measurement window"
exit 124
