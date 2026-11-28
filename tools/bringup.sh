#!/usr/bin/env bash
set -euo pipefail
tools_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
exec python3 "$tools_dir/bringup.py" "$@"
