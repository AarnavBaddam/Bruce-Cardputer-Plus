#!/usr/bin/env bash
# Static RAM report for a built ELF: section totals + the 40 largest RAM-resident symbols.
# Usage: tools/ram_report.sh path/to/firmware.elf
# Only symbols at internal-RAM addresses (0x3FC8_0000..0x3FD0_0000) are counted; flash rodata
# (0x3C...) costs no RAM even if nm marks it 'd'.
set -euo pipefail
elf=${1:?usage: $0 firmware.elf}
bin=$(dirname "$(ls ~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-nm)")
"$bin/xtensa-esp-elf-size" -A "$elf" | awk '/\.dram0\.(data|bss)/ {print; t+=$2} END {print "STATIC_RAM_TOTAL", t}'
"$bin/xtensa-esp-elf-nm" -S --size-sort -C "$elf" | python3 -c '
import sys
rows = []
for l in sys.stdin:
    p = l.split(None, 3)
    if len(p) == 4:
        a, s = int(p[0], 16), int(p[1], 16)
        if 0x3FC80000 <= a < 0x3FD00000:
            rows.append((s, p[3].strip()))
rows.sort(reverse=True)
for s, n in rows[:40]:
    print(f"{s:7d} {n[:100]}")
'
