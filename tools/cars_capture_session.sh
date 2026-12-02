#!/usr/bin/env bash
# Run under a dedicated Xvfb display. Capture the real display, not game files.
set -euo pipefail
out=$1
log=$2
shift 2
mkdir -p "$out"
timeout --signal=TERM --kill-after=10s 960s "$@" >"$log" 2>&1 &
pid=$!
start=$SECONDS
cleanup(){
  if kill -0 "$pid" 2>/dev/null; then kill -TERM "$pid" 2>/dev/null || true; fi
}
trap cleanup EXIT
trap 'exit 130' INT TERM
capture(){
  local elapsed=$((SECONDS-start))
  local name
  printf -v name 'screen-%04ds.jpg' "$elapsed"
  if timeout 8s import -silent -window root -quality 84 "$out/$name"; then
    echo "[SCREEN] captured at ${elapsed}s"
  else
    rm -f "$out/$name"
    echo "[SCREEN] capture failed at ${elapsed}s" >&2
  fi
  tail -n 100000 "$log" | grep -E '^\[PROGRESS\] GetLastError=' | tail -1 || true
}
next=10
while kill -0 "$pid" 2>/dev/null; do
  elapsed=$((SECONDS-start))
  if ((elapsed>=next)); then
    capture
    next=$((SECONDS-start+30))
  fi
  sleep 1
done
rc=0
wait "$pid" || rc=$?
trap - EXIT
{
  echo "runner_exit=$rc"
  echo "wall_seconds=$((SECONDS-start))"
  echo "screen_files=$(find "$out" -maxdepth 1 -name '*.jpg' | wc -l)"
  grep -E '^\[MEASURE(-STOP|-SECTION|-CROSSINGS)?\]|^\[CARS\] Presents=|^\[ERRO\]' "$log" | tail -20 || true
} > "$out/summary.txt"
exit "$rc"
