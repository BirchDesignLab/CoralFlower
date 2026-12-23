/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 CoralFlower contributors */
/* ENDLESS: whatever plays climbs for ever and never arrives, or falls for ever (OCT+ / OCT- held on HOME).
 *
 * Shepard's stairs, by Risset's glissando, over the whole mix: three copies of it an octave apart, all sliding at one
 * speed. Each comes in silent an octave and a half under the real pitch, is loudest as it passes it, and is gone an
 * octave and a half over it, where it starts again from under. The sum always rises and is never higher.
 *
 * A copy is a delay line read at another speed: two taps half a grain apart, each faded out where it jumps back. The
 * line is mono at half the rate; the right side reads it a quarter of a grain apart, so the copies spread out.
 *
 * Letting go: the slide goes on, faster, to the next place where a copy is at the real pitch, and the mix itself comes
 * back over it there, in tune. Main loop: en.dir. The effects' interrupt: the rest. Included by cf_fx.c. */
#ifndef CF_ENDLESS_H
#define CF_ENDLESS_H

#define EN_N 2048u                               /* the line: 93 ms at half the rate */
#define EN_W 1920                                /* a grain: 87 ms */
#define EN_OCT_S 11u                             /* seconds an octave */
#define EN_LAND 5u                               /* .. this much faster on the way home */
#define EN_THIRD 0x55555555u                     /* an octave: the copies' path is three, 2^32 long */

/* the SRAM beside the Bluetooth stack's state (app.ld .ble_bss, zeroed at power-on): the pool keeps its 8 KB spare */
#define CF_SPARE __attribute__((section(".ble_bss"), aligned(4)))
static int16_t en_line[EN_N] CF_SPARE;
static int16_t cf_scope[64];                     /* the sound, every eighth sample: the flower trembles with it */
static struct {
    volatile int8_t dir;                         /* 1 up, -1 down, 0: home */
    int8_t way;                                  /* the way it slides now */
    uint8_t live;                                /* 1 sliding, 2 home: the mix comes back */
    uint32_t at;                                 /* the first copy's place on the path; half way: the real pitch */
    int32_t wet;                                 /* Q15 */
    uint32_t w, sw;
    int32_t half;                                /* the sample waiting for its pair */
    int32_t tap[3];                              /* each copy's delay, Q16 half-rate samples */
} en;

static int32_t en_ratio(uint32_t at)             /* 2 ^ (3 at - 1.5) in Q14 */
{
    uint32_t o = (uint32_t)(((uint64_t)at * 3u) >> 16);             /* octaves in Q16, 0 .. 3 */
    int32_t f, r;
    o += 0x8000u;                                /* (from -2: a whole octave under the path's start) */
    f = (int32_t)(o & 0xFFFFu) >> 1;             /* Q15 */
    r = 2518 * f >> 15;                          /* 1 + .69515 f + .22800 f^2 + .07684 f^3: within half a cent */
    r = (r + 7471) * f >> 15;
    r = (r + 22779) * f >> 15;
    return ((32768 + r) << (o >> 16)) >> 3;
}

static void cf_endless(int32_t *l, int32_t *r, uint32_t n)
{
    int32_t gain[3], step[3], wet_to, dw;
    uint32_t i, k, slide;
    for (i = 7; i < n; i += 8u)
        cf_scope[en.sw++ & 63u] = (int16_t)clamp((l[i] + r[i]) >> 3, -32767, 32767);
    if (en.dir && en.live == 2u)
        en.live = 1;
    if (en.dir && !en.live) {                    /* from the pitch it has */
        en.live = 1;
        en.at = 0x80000000u;
        for (k = 0; k < 3u; k++)
            en.tap[k] = (EN_W / 6 + (int32_t)k * EN_W / 3) << 16;
        for (i = 0; i < EN_N; i++)
            en_line[i] = 0;
        en.wet = 0;
    }
    if (!en.live)
        return;
    if (en.dir)
        en.way = en.dir;
    /* how far a block slides: 2^32 is three octaves */
    slide = (uint32_t)(4294967296ull / (3u * EN_OCT_S * FS)) * n;
    wet_to = 32768;
    if (en.live == 2u)
        slide = 0;
    else if (!en.dir) {                          /* home: to a copy at the real pitch, then the mix over it */
        uint32_t off = (en.at + 0x80000000u) % EN_THIRD, left = en.way > 0 ? (EN_THIRD - off) % EN_THIRD : off;
        slide *= EN_LAND;
        if (left <= slide) {
            slide = left;
            en.live = 2;
        }
    }
    if (en.live == 2u)
        wet_to = 0;
    en.at += en.way > 0 ? slide : 0u - slide;
    dw = clamp(wet_to - en.wet, -(int32_t)n * 4, (int32_t)n * 4);     /* (0.19 s) */
    for (k = 0; k < 3u; k++) {
        uint32_t at = en.at + k * EN_THIRD;
        int32_t s = sine_i(at >> 1);             /* half a sine over the path, squared */
        gain[k] = (s * s >> 15) * 9 >> 4;                   /* (Q14: at most 1.1) */
        step[k] = (16384 - en_ratio(at)) * 2;    /* Q16 half-rate samples a sample */
    }
    for (i = 0; i < n; i++) {
        int32_t in = clamp((l[i] + r[i]) >> 2, -32767, 32767), ol = 0, or_ = 0, wet = en.wet + dw * (int32_t)i / (int32_t)n;
        if (en.w & 1u)
            en_line[en.w >> 1 & (EN_N - 1u)] = (int16_t)((en.half + in) >> 1);
        else
            en.half = in;
        en.w++;
        for (k = 0; k < 3u; k++) {
            uint32_t t, base = (en.w << 15) - (3u << 16);            /* Q16: the newest sample but one */
            int32_t d = en.tap[k] + step[k];
            if (d < 0) d += EN_W << 16;
            else if (d >= EN_W << 16) d -= EN_W << 16;
            en.tap[k] = d;
            for (t = 0; t < 4u; t++) {           /* left, right, and each one's other tap */
                uint32_t p, at;
                int32_t g, a, b;
                if (d >= EN_W << 16) d -= EN_W << 16;
                p = (uint32_t)(d >> 11) * 69905u;                   /* its place in the grain, 2^32 a grain */
                g = (32767 - sine_i(p + 0x40000000u)) >> 1;          /* a raised cosine: nothing where it jumps */
                at = base - (uint32_t)d;
                a = en_line[at >> 16 & (EN_N - 1u)];
                b = en_line[((at >> 16) + 1u) & (EN_N - 1u)];
                a += (b - a) * (int32_t)(at >> 1 & 0x7FFFu) >> 15;
                a = (a * g >> 15) * gain[k] >> 14;
                if (t & 1u) or_ += a; else ol += a;
                d += EN_W << 14;
            }
        }
        l[i] = (int32_t)(((int64_t)l[i] * (32768 - wet) + (int64_t)ol * 2 * wet) >> 15);
        r[i] = (int32_t)(((int64_t)r[i] * (32768 - wet) + (int64_t)or_ * 2 * wet) >> 15);
    }
    en.wet += dw;
    if (en.live == 2u && !en.wet)
        en.live = 0;
}
#endif
