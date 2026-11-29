#!/usr/bin/env bash
# Compare readable UI text between two firmware images.
# Usage: tools/string_parity.sh BASELINE.bin NEW.bin
# "ONLY IN BASELINE" lists text the new image lost: anything readable there is a regression.
set -euo pipefail
[ $# -eq 2 ] || { echo "usage: $0 BASELINE.bin NEW.bin" >&2; exit 2; }
d=$(mktemp -d)
f() { strings -n 6 "$1" | grep -E "^[A-Za-z][A-Za-z0-9 %:.'/()+-]{4,40}$" | grep ' ' | sort -u; }
f "$1" > "$d/base"
f "$2" > "$d/new"
echo "== ONLY IN BASELINE (lost):"
comm -23 "$d/base" "$d/new"
echo "== ONLY IN NEW (added):"
comm -13 "$d/base" "$d/new"
rm -rf "$d"
