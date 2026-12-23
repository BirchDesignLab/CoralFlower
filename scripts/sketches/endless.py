#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A sketch, not firmware: ENDLESS. Chords that climb for ever, drums that speed up for ever, a flower you fall into for
ever; after 16 s all of it is exactly where it began.

    python scripts/sketches/endless.py OUTDIR      -> endless.wav, frames/*.png (240 x 240), a proof on stdout

Every part is a function of x = layer + t / T alone, and a layer is silent (or out of sight) at both ends of x. So at
t = T each layer has become the next one and nothing has moved: Shepard's scale (1964), Risset's glissando and rhythm.
The chord's phases are the integral of 2^x, which is 2^x again: the loop has no seam to hide."""
import sys
import wave
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

FS, T, TURNS = 44100, 16.0, 2
OCT = 8                                                # the chord's octaves
CHORDS = ((0, 7, 15, 22), (8, 15, 24, 31), (3, 10, 19, 26), (10, 17, 26, 33))   # F#m7 D A E, in the unit's own key
F0 = 46.249 / 2                                        # F#0
LAYERS = 5                                             # the drums' tempi, each twice the last
B0 = 0.55                                              # beats a second at x = 0


def chords(n):
    t = np.arange(n) / FS
    out = np.zeros((n, 2))
    for c, tones in enumerate(CHORDS):
        u = (t / T * 4 - c + 2) % 4 - 2                # where in its quarter of the turn
        env = np.clip((u + .10) / .16, 0, 1) * np.clip((1.10 - u) / .30, 0, 1)
        env = env * env * (3 - 2 * env) * (.62 + .38 * np.exp(-np.clip(u, 0, 9) * 3.2))
        on = env > 0
        for i, s in enumerate(tones):
            for k in range(OCT):
                x = (s / 12 + k + t[on] / T) % OCT
                a = np.sin(np.pi * x / OCT) ** 4 * env[on]
                ph = 2 * np.pi * F0 * T / np.log(2) * 2 ** x
                for side in (0, 1):
                    d = (1 if side else -1) * (3 + 2 * i)     # whole turns a loop: the two ears drift, and meet again
                    p = ph + 2 * np.pi * d * t[on] / T
                    out[on, side] += a * np.sin(p + (.35 + .9 * a) * np.sin(p + .6 * i))
    return out / np.abs(out).max()


def drums(n):
    out, rng = np.zeros((n, 2)), np.random.default_rng(1)
    noise = rng.standard_normal(FS)
    g = B0 * T / np.log(2)
    hits = []
    for j in range(LAYERS):
        for b in range(int(np.ceil(g * 2 ** j)), int(g * 2 ** (j + 1)) + 1):
            x = np.log2(b / g)
            if not j <= x < j + 1:
                continue
            a = np.sin(np.pi * x / LAYERS) ** 2.2
            m = int(FS * .5 * 2 ** (-x / 2.2))
            s = np.arange(m) / FS
            fade = (1 - np.arange(m) / m) ** 2
            if b % 2 == 0:                             # (the next layer's every other beat is this layer's beat)
                f = 43 * 2 ** (x * .42)
                hit = np.sin(2 * np.pi * (f * s + f * 3.2 * .022 * (1 - np.exp(-s / .022)))) * np.exp(-s * (5 + 3 * x))
                hit = np.tanh(2.2 * hit) * .95
            else:
                h = np.diff(noise[:m + 1])
                hit = h * np.exp(-s * (26 + 16 * x)) * .42
            pos = int(round((x - j) * T * FS)) % n
            pan = .5 + .28 * np.sin(2.4 * b)
            idx = (pos + np.arange(m)) % n             # (tails run on into the next turn)
            out[idx, 0] += a * hit * fade * np.sqrt(1 - pan) * 1.4
            out[idx, 1] += a * hit * fade * np.sqrt(pan) * 1.4
            hits.append(((x - j) * T, a, b % 2 == 0))
    return out / np.abs(out).max(), sorted(hits)


PAL = np.array([(16, 10, 28), (54, 24, 68), (120, 34, 92), (232, 74, 110), (255, 140, 120), (255, 196, 72), (255, 240, 214),
                (18, 92, 84), (34, 150, 78), (170, 226, 70)], float)
RINGS = ((3, 4, 6), (3, 3, 5), (2, 3, 4), (7, 8, 9), (2, 3, 6), (4, 5, 6), (1, 2, 3), (7, 7, 8))   # edge, petal, vein
BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16


def frame(t, hits):
    n = 120
    y, x = np.mgrid[0:n, 0:n] - (n - 1) / 2
    r, th = np.hypot(x, y) + 1e-6, np.arctan2(y, x)
    beat = sum(a * np.exp(-((t - h) % T) * 9) for h, a, low in hits if low and (t - h) % T < .5)
    turn = 2 * np.pi * t / T
    im = np.tile(PAL[0], (n, n, 1))
    q = len(RINGS)
    zoom = t / T * q                                   # a whole set of rings a turn: the same picture again
    lim = BAYER[np.arange(n)[:, None] % 4, np.arange(n) % 4]
    for i in range(int(zoom) - 24, int(zoom) + 3):     # the biggest first, each smaller one on top of it
        size = 1.6 * 2 ** ((zoom - i) / 2.35) * (1 + .05 * beat)
        if not .4 < size < 260:
            continue
        petals = 8
        a = (th + i * np.pi / petals + turn * 2 / petals + .10 * np.sin(turn * 2 + i)) * petals / (2 * np.pi)
        a = np.abs(a - np.round(a)) * 2
        edge = size * (.60 + .40 * np.sqrt(np.clip(1 - a ** 2.2, 0, 1)))
        inside, depth = r < edge, r / edge
        c = RINGS[i % q]
        shade = np.where(depth + (lim - .5) * .22 > .90, c[0], np.where((a < .16) & (depth < .82), c[2], c[1]))
        dark = (depth < .62 + (lim - .5) * .3)
        col = PAL[shade] * np.where(dark, .72, 1)[..., None]
        im[inside] = col[inside]
    im = np.clip(im * (.92 + .16 * min(beat, 1)), 0, 255).astype(np.uint8)
    return Image.fromarray(im).resize((240, 240), 0)


def save(job):
    i, hits, d = job
    frame(i / 30, hits).save(d / "frames" / f"{i:04d}.png")


def main():
    d = Path(sys.argv[1])
    (d / "frames").mkdir(parents=True, exist_ok=True)
    n = int(T * FS)
    c, (b, hits) = chords(n), drums(n)
    mix = np.tanh(1.15 * (.60 * c + .62 * b))
    mix *= .89 / np.abs(mix).max()
    seam, usual = np.abs(mix[0] - mix[-1]).max(), np.quantile(np.abs(np.diff(mix, axis=0)), .999)
    print(f"the seam: a step of {seam:.4f} from the last sample to the first; inside the loop 0.1% are over {usual:.4f}")
    w = np.hanning(FS)
    cent = [np.average(np.log2(np.fft.rfftfreq(FS, 1 / FS)[20:8000]), weights=np.abs(np.fft.rfft(np.roll(c[:, 0], -i * FS)[:FS] * w))[20:8000] ** 2)
            for i in range(int(T))]
    print("the chord's average pitch, octaves over its mean, each second:", " ".join(f"{v - np.mean(cent):+.2f}" for v in cent))
    pcm = (np.tile(mix, (TURNS, 1)) * 32767).astype("<i2")
    with wave.open(str(d / "endless.wav"), "wb") as f:
        f.setnchannels(2), f.setsampwidth(2), f.setframerate(FS), f.writeframes(pcm.tobytes())
    with ProcessPoolExecutor(8) as ex:
        list(ex.map(save, [(i, hits, d) for i in range(int(T * 30))], chunksize=20))
    print("drum hits a turn:", len(hits), "; frames:", int(T * 30))


if __name__ == "__main__":
    main()
