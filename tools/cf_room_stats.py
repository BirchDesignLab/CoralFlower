#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""What the room hears (firmware/src/cf_room.h), and what it costs, on an FM-1 over USB-MIDI. Read-only: 88 ROOM REPORT
and 85 AUDIO STATS (cf_backup.c).

One line a read: the devices here, the advertisements a second, the audio's longest half and its share of 2902 us, the
halves late; then a cell per device, nearest first: its tag, its strength, its loudness 0..127, the advertisements a
second, * when it played.

  cf_room_stats.py [--port NAME] [--seconds N] [--interval S] [--play NOTE,NOTE ...] [--clock BPM] [--wav FILE] [--json FILE]
                   [--wait-open S] [--wait-drums S]

--play holds these MIDI notes on channel 1 meanwhile (GLO > MIDI > NOTES IN: they press the FM-1's keys). --clock sends
MIDI Start and Clock at BPM, Stop at the end. --wav records the FM-1's USB audio (needs sounddevice and numpy). --json
keeps every read. The room is opened on the FM-1 itself (hold ARP): --wait-open waits for that, S seconds at most;
--wait-drums for the sequencer's drums.
"""
import argparse
import json
import sys
import threading
import time
import wave

from cf_audio_stats import HALF_US, read as read_audio
from fm1_install import BackupError, InstallError, MidiBackend, Updater, bk_r32, open_backup

COMMAND = 88
HEAD = ("ms", "open", "ble_mode", "all", "hi", "lo")


def decode(data):
    if len(data) < 2 or data[0] != 1 or len(data) != 2 + 5 * data[1] or (data[1] - len(HEAD)) % 3:
        raise BackupError("unexpected ROOM REPORT reply (a build without the room?)")
    v = [bk_r32(data, 2 + 5 * i) for i in range(data[1])]
    r, flies = dict(zip(HEAD, v)), []
    for a, b, age in zip(*[iter(v[len(HEAD):])] * 3):
        if age < 9000:
            flies.append({"tag": f"{a & 4095:03x}", "note": a >> 12 & 127, "hits": a >> 20 & 255, "near": (b & 65535) / 64,
                          "level": b >> 16 & 255, "heard": b >> 24, "age_ms": age})
    r["flies"] = sorted(flies, key=lambda f: -f["near"])
    return r


def record(path, stop, says):
    import numpy as np
    import sounddevice as sd
    dev = [i for i, d in enumerate(sd.query_devices()) if d["max_input_channels"] >= 1 and
           any(w in d["name"] for w in ("CoralFlower", "FM-1")) and sd.query_hostapis(d["hostapi"])["name"] == "Windows WASAPI"]
    dev = dev or [i for i, d in enumerate(sd.query_devices()) if d["max_input_channels"] >= 1 and
                  any(w in d["name"] for w in ("CoralFlower", "FM-1"))]
    if not dev:
        says.append("no USB audio input found")
        return
    info, blocks = sd.query_devices(dev[0]), []
    fs, ch = int(info["default_samplerate"]), min(2, info["max_input_channels"])
    with sd.InputStream(device=dev[0], samplerate=fs, channels=ch, dtype="int16",
                        callback=lambda x, *_: blocks.append(x.copy())):
        stop.wait()
    x = np.concatenate(blocks) if blocks else np.zeros((0, ch), "int16")
    with wave.open(path, "wb") as w:
        w.setnchannels(ch), w.setsampwidth(2), w.setframerate(fs), w.writeframes(x.tobytes())
    says.append(f"{path}: {len(x) / fs:.1f} s at {fs} Hz, peak {int(abs(x.astype('int32')).max()) if len(x) else 0}")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port", default="CoralFlower")      # (Windows names it "CoralFlower FM-1" or "CoralFlower In")
    p.add_argument("--seconds", type=float, default=20)
    p.add_argument("--interval", type=float, default=1)
    p.add_argument("--play", default="")
    p.add_argument("--clock", type=float)
    p.add_argument("--wav")
    p.add_argument("--json")
    p.add_argument("--wait-open", type=float, default=0)
    p.add_argument("--wait-drums", type=float, default=0)
    a = p.parse_args()
    notes = [int(n) for n in a.play.split(",") if n]
    link = out = None
    stop, threads, says, kept = threading.Event(), [], [], []
    try:
        link, info = open_backup(Updater(MidiBackend(), a.port))
        print(f"# {info[0]}")
        read = lambda: decode(link.request(COMMAND, []))
        end = time.monotonic() + a.wait_open
        while a.wait_open and not read()["open"]:
            if time.monotonic() > end:
                print("the room was not opened", file=sys.stderr)
                return 2
            time.sleep(0.5)
        end, was = time.monotonic() + a.wait_drums, read_audio(link)["non3"]
        while a.wait_drums and read_audio(link)["non3"] - was < 3:
            if time.monotonic() > end:
                print("no drums were played", file=sys.stderr)
                return 2
            time.sleep(0.5)
        if notes or a.clock:
            import rtmidi
            out = rtmidi.MidiOut()
            out.open_port(next(i for i, n in enumerate(out.get_ports()) if a.port in n))
        if a.wav:
            threads.append(threading.Thread(target=record, args=(a.wav, stop, says)))

        def clock():                                     # 24 a quarter; the next by the clock, not by the sleep
            step, t = 60.0 / a.clock / 24.0, time.monotonic()
            out.send_message([0xFA])
            while not stop.is_set():
                out.send_message([0xF8])
                t += step
                time.sleep(max(0.0, t - time.monotonic()))
            out.send_message([0xFC])
        if a.clock:
            threads.append(threading.Thread(target=clock))
        for t in threads:
            t.start()
        prev, load = read(), read_audio(link)
        for n in notes:
            out.send_message([0x90, n, 100])
        t0, top, late = time.monotonic(), 0, 0
        while time.monotonic() - t0 < a.seconds:
            time.sleep(a.interval)
            r, v = read(), read_audio(link)
            dt = max(1, r["ms"] - prev["ms"]) / 1000
            was = {f["tag"]: f for f in prev["flies"]}
            top, late = max(top, v["win_max_us"]), late + v["late"] - load["late"]
            cells = []
            for f in r["flies"]:
                w = was.get(f["tag"], f)
                cells.append(f"{f['tag']} {f['near']:3.0f}/{f['level']:<3d}{(f['heard'] - w['heard'] & 255) / dt:4.1f}"
                             + ("*" if f["hits"] != w["hits"] else " "))
            print(f"{time.monotonic() - t0:5.1f} {'open' if r['open'] else 'shut'} {len(r['flies']):2d} here "
                  f"{(r['all'] - prev['all']) / dt:5.1f}/s | {v['win_max_us']:4d} us {100 * v['win_max_us'] // HALF_US:3d}% "
                  f"late {v['late'] - load['late']} sheds {v['sheds'] - load['sheds']} drums {v['non3'] - load['non3']} | " + " | ".join(cells), flush=True)
            kept.append({**r, "audio_us": v["win_max_us"], "late": v["late"],
                         "sheds": v["sheds"], "drums": v["non3"]})
            prev, load = r, v
        print(f"# longest half {top} us, {100 * top // HALF_US}% of the time there is; {late} late")
        return 0
    except KeyboardInterrupt:
        return 0
    except (InstallError, TimeoutError, OSError) as e:
        print(str(e), file=sys.stderr)
        return 1
    finally:
        if out:
            for n in notes:
                out.send_message([0x80, n, 0])
        stop.set()
        for t in threads:
            if t.is_alive():
                t.join(3)
        for s in says:
            print("#", s)
        if a.json and kept:
            with open(a.json, "w", encoding="utf-8") as f:
                json.dump(kept, f)
        if link:
            link.link.close()


if __name__ == "__main__":
    raise SystemExit(main())
