#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# How much flash and RAM each feature costs, to see what a leaner build frees.
#   python tools/build.py --gen-only      (once: build/gen)
#   sh scripts/size_by_feature.sh         (Linux or WSL: gcc, nm, python3)
# A proxy, not the device build: x86-64 gcc -Os on the emulator's unit, so no USB, BLE or flash driver, and code
# density differs from pi32v2. Data tables are exact. Inlined functions count for the file that called them.
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
gcc -Os -g -w -std=gnu11 -fno-pic -ffunction-sections -fdata-sections -Itools/emu/web/compat -Ibuild/gen \
    -Ifirmware/src -DEMU_WEB '-DFELUCCA_VERSION="size"' -c tools/emu/web/emu_web.c -o "$T/unit.o"
nm -S -l --defined-only "$T/unit.o" > "$T/nm.txt"
python3 - "$T/nm.txt" <<'P'
import collections, os, re, sys
GROUPS = [("Biotron", r"cf_bio|cf_garden"), ("sequencer + song", r"cf_seq|cf_loop"),
          ("drum machine", r"cf_drum|cf_dm|eng_drum|drum_"), ("(emulator only)", r"emu|cf_headless|hostsim")]
flash, ram = collections.Counter(), collections.Counter()
for line in open(sys.argv[1]):
    m = re.match(r"\S+ (\S+) (\w) (\S+)(?:\s+(.*):(\d+))?$", line.strip())
    if m:
        name = os.path.basename(m[4]) if m[4] else "?"
        (ram if m[2] in "bBdD" else flash)[name] += int(m[1], 16)
def group(name):
    return next((g for g, pattern in GROUPS if re.match(pattern, name)), "everything else")
gf, gr = collections.Counter(), collections.Counter()
for n, v in flash.items(): gf[group(n)] += v
for n, v in ram.items(): gr[group(n)] += v
for g, v in gf.most_common(): print(f"{g:18s} flash {v:7d}   ram {gr[g]:7d}")
print("\nlargest files, flash:")
for n, v in flash.most_common(20): print(f"  {n:22s}{v:8d}")
P
