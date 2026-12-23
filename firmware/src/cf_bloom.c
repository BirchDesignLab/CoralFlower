/* SPDX-License-Identifier: GPL-3.0-only
 * CoralFlower: THE ENDLESS FLOWER, the whole screen.
 *
 * You look down into a flower with a flower in its heart, and fall into it. Every ring of petals is a note of a chord
 * you played: its colour is the note's, its outline the chord's quality, its petals' number the chord's size. A new
 * chord blooms in the middle and the ones before it travel outwards, so what passes you is the music you just made.
 * Notes send light out through it, and the petals' edges tremble with the sound itself (cf_endless.h's scope).
 *
 * HOME pressed on HOME opens it and shuts it, any other control brings the page back; ENDLESS (OCT held) opens it.
 *
 * A ring is a radius in logarithms (cf_bloom_lut.h: 128 an octave), BL_GAP from the next: growing is an addition, and
 * the ring a pixel is in a division away. 120 x 120 double pixels into the framebuffer, integers only. Main loop.
 * Included by cf_ui.c. */
#include "cf_bloom_lut.h"

#define BL_RINGS 64                              /* rings kept: falling back up, they come again */
#define BL_GAP 62                                /* a ring is 1.4 times the one inside it */
#define BL_SEEN ((BL_LMAX + 100) / BL_GAP + 2)
#define BL_NWAVE 5
#define BL_LAP (BL_RINGS * BL_GAP * 256)

typedef struct { uint8_t petals, shape, ramp, leaf; } bl_ring_t;
static struct {
    bl_ring_t ring[BL_RINGS];
    fl_chord_t chord;                            /* what new rings are made of */
    int32_t z;                                   /* how deep: Q8, 128 << 8 an octave */
    int32_t rush, made;                          /* depth still to plunge; the newest ring there is */
    int32_t spin, twist;                         /* Q4 1/1024 turns: all of it, and each ring over the last */
    int32_t wave[BL_NWAVE];                      /* light on its way out: its radius, Q4 */
    int32_t open;                                /* the iris: a radius, 0 shut */
    uint32_t serial, pulses, beat;
    uint8_t on, src, tone, iw, key;              /* (key: where the light on the keys starts) */
    int8_t speed;                                /* ENDLESS: -100 .. 100 */
} bl CF_SPARE;

static int bl_floor(int32_t a, int32_t b) { return (int)(a >= 0 ? a / b : -((-a + b - 1) / b)); }

static void bl_make(int i)                       /* ring i, of the chord there is: its notes in turn, then leaves */
{
    static const uint8_t PETALS[9] = {8, 9, 6, 6, 8, 10, 12, 12, 12}, SHAPE[8] = {1, 1, 2, 3, 4, 5, 5, 0};
    static const uint8_t LEAF[3] = {FL_R_LIME, FL_R_JADE, FL_R_SAGE};
    bl_ring_t *r = &bl.ring[i & (BL_RINGS - 1)];
    const fl_chord_t *c = &bl.chord;
    uint32_t n = c->n > 8u ? 8u : c->n;
    r->petals = PETALS[n];
    r->shape = SHAPE[c->quality & 7u];
    if (!n || bl.tone >= n) {
        r->ramp = LEAF[c->root % 3u];
        r->leaf = 1;
        bl.tone = 0;
        return;
    }
    r->ramp = fl_plant_ramp(c->note[bl.tone++]);
    r->leaf = 0;
}

static void bl_open(int on)
{
    if (!on && !bl.on)
        return;
    if (on && !bl.on && !bl.open)
        bl.serial = ~0u;                         /* (the chord there is blooms as it opens) */
    if (on && !bl.chord.n) {                     /* the first time: the key's own chord, so there is a flower */
        int i, t = cs.chord.tonic, m = cs.chord.scale == CF_SC_MINOR;
        bl.chord.n = 3;
        bl.chord.root = (uint8_t)t;
        bl.chord.note[0] = (uint8_t)(60 + t);
        bl.chord.note[1] = (uint8_t)(64 - m + t);
        bl.chord.note[2] = (uint8_t)(67 + t);
        bl.chord.quality = m ? FL_Q_MINOR : FL_Q_MAJOR;
        for (i = -(int)BL_RINGS + 1; i <= 0; i++)
            bl_make(i);
    }
    bl.on = (uint8_t)!!on;
    cu.pop = POP_NONE;
}
/* The panel's link, SPI1's clock lsb / (pace + 1): a whole screen is 77 ms at the usual 12 MHz (LCD_BAUD 4). The flower
 * changes all of it every frame, so it may go faster than the pages do; it goes back as the flower shuts */
#ifndef LCD_BAUD                                 /* (the emulator: no panel) */
#define LCD_BAUD 4u
#endif
#ifndef BL_PACE
#define BL_PACE 1u                               /* 30 MHz: tried on the owner's unit */
#endif
static struct { uint32_t frames, draw_us, send_us, worst_us; uint8_t pace, now; } bl_fps = {.pace = BL_PACE, .now = LCD_BAUD};
static void bl_pace(uint32_t p)
{
    if (bl_fps.now != p)
        lcd_pace(bl_fps.now = (uint8_t)p);
}
static int bl_full(void) { return bl.on && bl.open > BL_LMAX + 20; }   /* it covers the page: no need to draw that */

static void bl_tick(uint32_t dt)                 /* every frame, after cf_feed_plant */
{
    uint32_t i, sum = 0;
    int32_t v, lvl = flo.level >> 8;             /* 0 .. 255 */
    int step;
    if (!bl.on && !bl.open)
        return;
    if (dt > 120u)
        dt = 120u;
    bl.open = clampi(bl.open + (bl.on ? 3 : -4) * (int32_t)dt, 0, BL_LMAX + 60);
    /* a chord: it blooms in the middle, and everything before it is pushed out */
    if (cu_last_src && (cu_last_serial != bl.serial || cu_last_src != bl.src)) {
        bl.serial = cu_last_serial;
        bl.src = cu_last_src;
        bl.chord = flo.chord;
        bl.tone = 0;
        for (step = bl_floor((bl.z >> 8) - 500, BL_GAP) + 1; step <= bl.made; step++)
            bl_make(step);
        bl.rush = clampi(bl.rush + (3 * BL_GAP << 8), 0, 6 * BL_GAP << 8);
    }
    for (i = 0; i < 12u; i++)
        sum += flo.pulse_n[i];
    if (sum != bl.pulses) {                      /* a note: light from the middle */
        bl.pulses = sum;
        for (i = 0; i < CF_NKEYS; i++)
            if ((cf_sn.keys_held >> i) & 1u)
                bl.key = (uint8_t)i;
        bl.wave[bl.iw++ % BL_NWAVE] = 120 << 4;
    }
    for (i = 0; i < BL_NWAVE; i++)
        if (bl.wave[i] && (bl.wave[i] += (int32_t)dt * 28) > (BL_LMAX + 90) << 4)
            bl.wave[i] = 0;
    /* falling: a slow drift, faster the louder it is; a chord's plunge; the beat; ENDLESS */
    v = bl.speed < 0 ? bl.speed * 13 / 8 : 26 + lvl / 5 + bl.speed * 13 / 8;
    v = v * (int32_t)dt * 256 / 1000;
    {
        int32_t r = bl.rush * (int32_t)dt / 170;
        bl.rush -= r;
        v += r;
    }
    if (cf_sn.running && cf_sn.beat_ms != bl.beat) {
        bl.beat = cf_sn.beat_ms;
        bl.rush += (bl.speed < 0 ? -14 : 14) * 256;
    }
    bl.z += v;
    if (bl.z > BL_LAP || bl.z < -BL_LAP) {       /* (once round all the rings kept: the same picture, nearer 0) */
        v = bl.z > 0 ? 1 : -1;
        bl.z -= v * BL_LAP;
        bl.made -= v * BL_RINGS;
    }
    step = bl_floor(bl.z >> 8, BL_GAP);
    while (bl.made < step)
        bl_make(++bl.made);
    if (bl.made > step + BL_RINGS / 2)           /* (fallen back a long way: what was in there is forgotten) */
        bl.made = step + BL_RINGS / 2;
    bl.spin += (int32_t)dt * (bl.speed < 0 ? -1 : 1) * (6 + lvl / 24) / 8;
    bl.spin %= 1024 << 4;
    bl.twist = fl_fsin((int32_t)(cu.now / 23u)) / 3 + bl.speed * 5;   /* petals between petals, then spirals */
}

/* The keys while it is open: each note's light runs out over them from the key played; in ENDLESS the chord's notes
 * themselves climb (or fall) along the keyboard, where they sound */
static void bl_leds(uint8_t *lit, uint8_t *mid, uint8_t *dim)
{
    int32_t k, i, best;
    if (!bl.on)
        return;
    for (k = 0; k < CF_NKEYS; k++) {
        best = 999;
        if (en.live) {
            /* the copies' slide past the real pitch, 1/256 semitones, an octave round */
            int32_t off = (int32_t)(((uint64_t)(en.at + 0x80000000u) * 36u * 256u) >> 32);
            for (i = 0; i < bl.chord.n && i < 8; i++) {
                int32_t d = ((k + 53) * 256 - bl.chord.note[i] * 256 - off) % 3072;
                d = d < 0 ? d + 3072 : d;
                d = d > 1536 ? 3072 - d : d;
                best = d < best ? d : best;
            }
            best = best < 100 ? 0 : best < 200 ? 1 : best < 300 ? 2 : 9;
        } else {
            for (i = 0; i < BL_NWAVE; i++) {
                int32_t r = ((bl.wave[i] >> 4) - 120) / 34, d = k - bl.key;
                if (!bl.wave[i])
                    continue;
                d = r - (d < 0 ? -d : d);        /* (behind the front: its tail) */
                if (d >= 0 && d < best)
                    best = d;
            }
        }
        if (best < 3)
            cf_led(best == 0 ? lit : best == 1 ? mid : dim, 14u + (uint32_t)k, 1);
    }
}

/* The picture. A pixel is in the smallest ring whose edge is outside it; the ring's shade goes from the light rim of
 * the petal down into the shadow of the ring above, dithered in 4 x 4 */
typedef struct {
    struct { const uint8_t *shape; int32_t edge; uint16_t petals, turn; uint8_t ramp, leaf; } rc[BL_SEEN];
    int32_t core;
    int8_t light[(BL_LMAX >> 2) + 24], wob[64];
    uint8_t first[(BL_LMAX >> 3) + 12];
} bl_frame_t;
static void bl_prepare(bl_frame_t *f)            /* a frame's rings, light and tremble */
{
    int32_t s0, pk, lvl = flo.level >> 8;
    int top = bl_floor(bl.z >> 8, BL_GAP), i, j;
    f->core = 90 + lvl / 2;
    s0 = (bl.z >> 8) - top * BL_GAP;             /* the newest ring's radius */
    for (j = 0; j < BL_SEEN; j++) {
        const bl_ring_t *r = &bl.ring[(top - j) & (BL_RINGS - 1)];
        int32_t a;
        f->rc[j].edge = s0 + j * BL_GAP;
        a = (bl.spin - f->rc[j].edge * bl.twist / BL_GAP) >> 4;     /* (a spiral over the radius: it turns as it grows) */
        f->rc[j].shape = bl_shape[r->shape];
        f->rc[j].petals = r->petals;
        f->rc[j].turn = (uint16_t)(a * r->petals + (((top - j) & 1) << 9));
        f->rc[j].ramp = r->ramp;
        f->rc[j].leaf = r->leaf;
    }
    for (i = 0; i < (int)sizeof f->first; i++) {    /* the first ring that could cover a radius (.. less the tremble) */
        j = bl_floor((i << 3) - 14 - s0, BL_GAP);
        f->first[i] = (uint8_t)clampi(j, 0, BL_SEEN - 1);
    }
    for (i = 0; i < (int)sizeof f->light; i++) {    /* the light at a radius: what travels, the glow in the heart, the rim */
        int32_t l = i << 2, v = 0;
        for (j = 0; j < BL_NWAVE; j++) {
            int32_t d = bl.wave[j] ? l - (bl.wave[j] >> 4) : 999;
            d = d < 0 ? -d : d * 2;              /* (sharp in front, a tail behind) */
            if (d < 84)
                v += (84 - d) * 26 / 84;
        }
        if (l < 420)
            v += (420 - l) * (6 + lvl / 20) / 420;
        if (l > 760)
            v -= (l - 760) / 7;
        f->light[i] = (int8_t)clampi(v, -30, 40);
    }
    for (i = 0, pk = 256; i < 64; i++)
        pk = clampi(cf_scope[i] < 0 ? -cf_scope[i] : cf_scope[i], pk, 32767);
    for (i = 0; i < 64; i++) {                   /* the sound itself round the edges, the same on both sides */
        int k = i < 16 ? 16 - i : i < 48 ? i - 16 : 80 - i;
        f->wob[i] = (int8_t)clampi(cf_scope[k & 63] * (lvl * 14 / 255) / pk, -14, 14);
    }
}
/* one row of double pixels, y 0 .. 119: their colours */
static void bl_row(const bl_frame_t *f, int y, uint8_t *out)
{
    static const uint8_t BAY[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    int qy = y < BL_Q ? BL_Q - 1 - y : y - BL_Q, j, x;
    const uint16_t *pr = bl_rad + qy * BL_Q;
    const uint8_t *pa = bl_ang + qy * BL_Q, *bay = BAY[y & 3];
    {
        for (x = 0; x < 2 * BL_Q; x++) {
            int qx = x < BL_Q ? BL_Q - 1 - x : x - BL_Q;
            int32_t l = pr[qx], a = pa[qx], in, v;
            uint32_t p;
            uint8_t c;
            a = y >= BL_Q ? (x >= BL_Q ? a : 511 - a) : (x >= BL_Q ? 1023 - a : 512 + a);
            v = -f->light[l >> 2];
            j = f->first[l >> 3];
            if (l < f->core) {
                c = l < f->core - 60 ? FL_INK : FL_C(FL_R_FIRE, 0);
            } else {
                l += f->wob[a >> 4];
                for (;; j++) {
                    p = ((uint32_t)a * f->rc[j].petals + f->rc[j].turn) & 1023u;
                    p = (p > 511u ? 1023u - p : p) >> 2;
                    in = f->rc[j].edge - f->rc[j].shape[p] - l;
                    if (in > 0 || j == BL_SEEN - 1)
                        break;
                }
                if (in < 5)
                    v += 58;                     /* the outline */
                else {
                    v += in < 15 ? 5 : 8 + in * 3 / 8;
                    if (p < 12u && in > 18)      /* the vein */
                        v -= f->rc[j].leaf ? 18 : 22;
                    else if (p > 104u)
                        v += 9;
                }
                v = (v + bay[x & 3]) >> 4;
                c = FL_C(f->rc[j].ramp, v < 0 ? 0 : v > 3 ? 3 : v);
            }
            out[x] = c;
        }
    }
}

static void bl_draw(void)                        /* over the page in the framebuffer, inside its iris */
{
    bl_frame_t f;
    uint8_t row[2 * BL_Q];
    int x, y;
    bl_prepare(&f);
    for (y = 0; y < 2 * BL_Q; y++) {
        const uint16_t *pr = bl_rad + (y < BL_Q ? BL_Q - 1 - y : y - BL_Q) * BL_Q;
        uint8_t *d = fb + 2 * y * FB_W;
        bl_row(&f, y, row);
        for (x = 0; x < 2 * BL_Q; x++, d += 2) {
            int32_t l = pr[x < BL_Q ? BL_Q - 1 - x : x - BL_Q];
            if (l <= bl.open)
                d[0] = d[1] = d[FB_W] = d[FB_W + 1] = bl.open <= BL_LMAX && l > bl.open - 14 ? FL_INK : row[x];
        }
    }
}

/* The whole screen. Every pixel changes every frame, so there is nothing to compare: it goes past the framebuffer, whose
 * room holds two quarters of the picture instead, one drawn while the other goes out. (In strips of 8 rows, 1 ms each,
 * the link stood still through every audio interrupt: 11 frames a second under a chord.) Then the page is drawn and
 * sent whole when it comes back (bl_page) */
#define BL_STRIP 30                              /* rows of double pixels */
_Static_assert(sizeof cv_px >= 2u * 240u * 2u * BL_STRIP * 2u && !(2 * BL_Q % (2 * BL_STRIP)), "two quarters in the framebuffer's room");
static uint8_t bl_dirty;                         /* the framebuffer holds the flower's strips */
static void bl_stream(void)
{
    bl_frame_t f;
    uint8_t row[2 * BL_Q];
    uint32_t which = 0, t = fm1_ticks(), wait = 0, t0 = t;
    int x, y;
    bl_prepare(&f);
    for (y = 0; y < 2 * BL_Q; y++) {
        uint32_t *px = (uint32_t *)(void *)fb + which * (BL_STRIP * 240u), *d = px + y % BL_STRIP * 240;
        bl_row(&f, y, row);
        for (x = 0; x < 2 * BL_Q; x++) {
            uint32_t c = fb_lut[row[x]];
            d[x] = d[x + 120] = c | c << 16;
        }
        if ((y & 7) == 7)
            CF_PUMP();
        if (y % BL_STRIP == BL_STRIP - 1) {
            t = fm1_ticks();
            lcd_blit(0, (uint32_t)(y + 1 - BL_STRIP) * 2u, 240, 2 * BL_STRIP, (const uint16_t *)(const void *)px);
            wait += fm1_ticks() - t;
            which ^= 1u;
        }
    }
    /* (the last quarter still goes out: the next frame starts in the other one) */
    bl_dirty = 1;
    fb_tiles_sent += FB_TX * FB_TY;
    bl_fps.frames++;
    bl_fps.send_us = wait / FM1_TICKS_PER_US;    /* standing still for the link */
    bl_fps.draw_us = (fm1_ticks() - t0 - wait) / FM1_TICKS_PER_US;
    if (bl_fps.draw_us + bl_fps.send_us > bl_fps.worst_us)
        bl_fps.worst_us = bl_fps.draw_us + bl_fps.send_us;
}
static void bl_page(void)                        /* before a page is drawn: the framebuffer and the link are its own again */
{
    if (!bl_dirty)
        return;
    bl_dirty = 0;
    lcd_sync();                                  /* (its last quarter) */
    bl_pace(LCD_BAUD);
    fb_fill(FL_BG);
    fb_full = 1;
}
