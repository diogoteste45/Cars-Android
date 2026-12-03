#!/usr/bin/env bash
set -euo pipefail
if (( $# != 4 )); then
    echo "Usage: $0 runner executable d3d9-library workdir" >&2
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
        for ((i=0;i<20;i++)); do
            kill -0 "$guest" 2>/dev/null || break
            sleep .1
        done
        kill -KILL "$guest" 2>/dev/null || true
        wait "$guest" 2>/dev/null || true
    fi
}
trap cleanup EXIT
deadline=$((SECONDS+240))
menu_seen=0
right_sent=0
for ((attempt=0; SECONDS<deadline; ++attempt)); do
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
       tesseract "$work/menu.png" "$work/menu" 2>/dev/null; then
        if (( ! menu_seen )) && grep -Eiq 'story mode' "$work/menu.txt" &&
           grep -Eiq 'enter|main menu' "$work/menu.txt"; then
            echo "[VISUAL] Main menu confirmed"
            menu_seen=1
        fi
        if (( menu_seen && ! right_sent )); then
            window=$(xdotool search --onlyvisible --name '[Cc]ars' | head -1 || true)
            if [[ -n "$window" ]] && xdotool windowfocus "$window" keydown Right; then
                sleep .2
                xdotool keyup Right
                right_sent=1
                echo "[INPUT] Right sent at the main menu"
            fi
        fi
        if (( right_sent )) && grep -Eiq 'arcade mode' "$work/menu.txt"; then
            echo "[VISUAL] Arcade Mode selected"
            exit 0
        fi
        if ((attempt%6==0)); then
            colors=$(identify -format '%k' "$work/menu.png")
            phase=unknown
            if grep -Eiq 'loading' "$work/menu.txt"; then phase=loading; fi
            if grep -Eiq 'licensed by|portions of|copyright' "$work/menu.txt"; then phase=credits; fi
            echo "[VISUAL] Sample $attempt: colors=$colors phase=$phase"
        fi
    fi
done
echo "[VISUAL] Arcade Mode not detected within the measurement window"
exit 124
