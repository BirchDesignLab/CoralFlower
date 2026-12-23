#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The endless flower on an FM-1 over USB-MIDI (89 BLOOM, cf_backup.c): its frame times, and trying things without a
hand on the unit. Nothing is kept: a restart has everything as it was.

  cf_bloom_ctl.py [--pace 1..8] [--open | --shut] [--way up|down|off] [--seconds N]

--pace: the panel's link while the flower is open, 60 MHz / (pace + 1): 4 is the usual 12 MHz, 2 is 20, 1 is 30."""
import argparse
import sys
import time

from cf_audio_stats import HALF_US, read as read_audio
from fm1_install import BackupError, InstallError, MidiBackend, Updater, bk_r32, open_backup

NAMES = ("ms", "state", "pace", "frames", "draw_us", "send_us", "worst_us", "tiles", "at")


def ask(link, *args):
    r = link.request(89, list(args))
    if len(r) != 2 + 5 * len(NAMES) or r[0] != 1:
        raise BackupError("unexpected BLOOM reply (a build without the endless flower?)")
    return dict(zip(NAMES, [bk_r32(r, 2 + 5 * i) for i in range(len(NAMES))]))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port", default="CoralFlower")
    p.add_argument("--pace", type=int, default=0, choices=range(0, 9))
    p.add_argument("--open", action="store_true")
    p.add_argument("--shut", action="store_true")
    p.add_argument("--way", choices=("down", "off", "up"))
    p.add_argument("--seconds", type=float, default=4)
    a = p.parse_args()
    link = None
    try:
        link, info = open_backup(Updater(MidiBackend(), a.port))
        print(f"# {info[0]}")
        prev = ask(link, a.pace, 2 if a.open else 1 if a.shut else 0, ("down", "off", "up").index(a.way) + 1 if a.way else 0)
        load = read_audio(link)
        end = time.monotonic() + a.seconds
        while time.monotonic() < end:
            time.sleep(1)
            r, v = ask(link), read_audio(link)
            dt = max(1, r["ms"] - prev["ms"]) / 1000
            print(f"{'open' if r['state'] & 1 else 'shut'}{' endless' if r['state'] >> 2 else ''}  pace {r['pace']} "
                  f"({60 / (r['pace'] + 1):.0f} MHz)  {(r['frames'] - prev['frames']) / dt:4.1f} frames/s  draw {r['draw_us'] / 1000:.1f} ms  "
                  f"send {r['send_us'] / 1000:.1f} ms  worst {r['worst_us'] / 1000:.1f} ms  tiles {(r['tiles'] - prev['tiles']) / max(1, r['frames'] - prev['frames']):.0f}/225"
                  f" | audio {100 * v['win_max_us'] // HALF_US}% late {v['late'] - load['late']}", flush=True)
            prev, load = r, v
        return 0
    except (InstallError, TimeoutError, OSError) as e:
        print(str(e), file=sys.stderr)
        return 1
    finally:
        if link:
            link.link.close()


if __name__ == "__main__":
    raise SystemExit(main())
