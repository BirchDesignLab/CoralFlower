#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The biggest RAM objects of the last device build, from its ELF: what a new feature could borrow or must fit beside.

    python scripts/pool_map.py [ELF] [N]"""
import struct
import sys
from pathlib import Path

elf = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).parent.parent / "build/coralflower.elf").read_bytes()
top = int(sys.argv[2]) if len(sys.argv) > 2 else 40
shoff, = struct.unpack_from("<I", elf, 32)
entsize, num, strndx = struct.unpack_from("<HHH", elf, 46)
sec = [struct.unpack_from("<10I", elf, shoff + i * entsize) for i in range(num)]
text = lambda s, o: elf[sec[s][4] + o:elf.index(b"\0", sec[s][4] + o)].decode()
names = [text(strndx, s[0]) for s in sec]
out = []
for i, s in enumerate(sec):
    if s[1] == 2:
        for o in range(s[4], s[4] + s[5], 16):
            n, value, size, info, _, shndx = struct.unpack_from("<IIIBBH", elf, o)
            if info & 15 == 1 and size and shndx < num and sec[shndx][2] & 1 or (info & 15 == 1 and size and shndx < num):
                out.append((size, names[shndx], f"{value:08x}", text(s[6], n)))
for r in sorted(out, reverse=True)[:top]:
    if "text" not in r[1] and "rodata" not in r[1]:
        print(f"{r[0]:7d}  {r[1]:14s} {r[2]}  {r[3]}")
