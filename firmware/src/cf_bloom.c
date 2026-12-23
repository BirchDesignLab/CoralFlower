/* SPDX-License-Identifier: GPL-3.0-only
 * CoralFlower: THE FLOWER FROM ABOVE, the whole screen.
 *
 * You look down into one flower at dusk. It is a bud while nothing sounds, its petals wound round each other. A chord
 * opens it, the outer petals first, unwinding as they spread; it stays open as long as the sound does, breathing; and
 * as the sound dies it folds back, the heart first, and darkens. A long note is a long flower. Silence is still.
 *
 * The chord is its kind: the root gives its colour (as on HOME), the quality its petals' outline, the number of notes
 * how many there are. Another chord opens on top of the last one, which goes down into the dusk under it; played fast,
 * or in ENDLESS, its colour goes through the petals there are, from the heart out. A note lets go a mote of pollen, and
 * one slow ring of light goes out over the petals.
 *
 * ENDLESS (cf_endless.h, OCT held): new petals are born in the heart and the outer ones go into the dark, or the other
 * way down: one whole flower an octave, so the picture and the pitch move at one pace.
 *
 * HOME pressed on HOME opens it and shuts it, any other control brings the page back.
 *
 * A ring of petals is a radius in logarithms (cf_bloom_lut.h: 128 an octave), so growing is an addition. 120 x 120
 * double pixels, integers only. Main loop. Included by cf_ui.c. */
#include "cf_bloom_lut.h"

#define BL_NEW 10                                /* rings of petals of the flower that lives */
#define BL_SEPALS BL_NEW                         /* .. and the green under them */
#define BL_LIVE (BL_NEW + 1)
#define BL_OLD 13                                /* rings of those that go down into the dusk */
#define BL_HEART 190                             /* the heart's radius: 2 double pixels */
#define BL_BUD 500                               /* a bud's: 10.6 */
#define BL_FULL 750                              /* an open flower's: 41 of the picture's 60 */
#define BL_MOTES 12
#define BL_STARS 26
#define BL_ONE 65536                             /* quite open */

typedef struct {
    int16_t edge, turn, twist, wait;             /* wait: ms until it takes this chord's colour */
    uint8_t petals, shape, ramp, from, hue, kind, sepal, alpha, deep;    /* hue: how much of ramp there is over from */
    int8_t tint;
} bl_ring_t;
typedef struct { uint32_t born; int16_t a; uint8_t ramp, way; } bl_mote_t;
static struct {
    bl_ring_t now[BL_LIVE], old[BL_OLD];
    bl_mote_t mote[BL_MOTES];
    fl_chord_t chord;
    int32_t open, vel;                           /* Q16, 1 / s: how far the petals are out */
    int32_t slide;                               /* ENDLESS: Q16 of a ring, 0 .. 1 */
    int32_t first;                               /* .. which petals the innermost ring is */
    int32_t yaw;                                 /* Q8 1/1024 turns */
    int32_t wave;                                /* the ring of light: its radius, Q4, 0 none */
    int32_t iris;                                /* the picture over the page: a radius, 0 shut */
    int32_t glow;                                /* the loudness as the eye takes it, Q8 */
    uint32_t serial, pulses, born;
    uint8_t on, src, m, im, green, kind;     /* m: this flower's rings of petals */
    int8_t speed;                                /* ENDLESS: -100 .. 100 */
} bl CF_SPARE;

static int32_t bl_ease(int32_t t)                /* 0 .. 65536, slow at both ends */
{
    int32_t q = clampi(t, 0, BL_ONE) >> 4;       /* Q12 */
    return (q * q >> 12) * (3 * 4096 - 2 * q) >> 8;
}

static int bl_nth(int k) { return ((k % bl.m) + bl.m) % bl.m; }
/* petals number k of this chord's flower, from the heart: colour and shape. After the outermost (ENDLESS) comes the heart
 * of the next flower round it */
static void bl_petals(bl_ring_t *r, int k)
{
    static const uint8_t SHAPE[8] = {1, 1, 2, 3, 4, 5, 5, 0};
    /* a flower is one colour, and one near it in its heart */
    static const uint8_t INNER[FL_NRAMPS] = {FL_R_COPPER, FL_R_FIRE, FL_R_FIRE, FL_R_JADE, FL_R_LIME, FL_R_SAGE, FL_R_ROSE,
                                             FL_R_PEACH, FL_R_FIRE, FL_R_SEA};
    int n = bl.chord.n;
    uint8_t ramp = fl_plant_ramp(bl.chord.note[0] % 12u == bl.chord.root ? bl.chord.note[0] : bl.chord.root);
    r->petals = (uint8_t)(n <= 1 ? 5 : n <= 3 ? 6 : n == 4 ? 7 : 8);
    r->sepal = 0;
    r->shape = SHAPE[bl.chord.quality & 7u];
    r->from = r->ramp;
    r->ramp = bl_nth(k) ? ramp : INNER[ramp];
    r->kind = bl.kind;
    r->hue = 0;
}

static uint8_t bl_fade(uint8_t is, int32_t to, uint32_t dt)
{
    return (uint8_t)(to > is ? clampi(is + (int32_t)dt / 3, 0, to) : clampi(is - (int32_t)dt / 6 - 1, to, 255));
}
static void bl_place(uint32_t dt)                /* the living flower's rings, from how far it is open */
{
    int m = bl.m, k, i, open;
    int32_t gap = (BL_FULL - BL_HEART) / m, tuck = (BL_BUD - BL_HEART) / m;
    int32_t breath = (fl_fsin((int32_t)(cu.now / 6u)) * 5 >> 14) + (bl.glow - 256) / 7;     /* louder: a little wider */
    bl_ring_t *r, *s = &bl.now[BL_SEPALS];
    for (k = 0; k < BL_NEW; k++) {
        /* the outer petals begin first, and are the last to fold */
        int32_t late = (int32_t)(m - 1 - (k < m ? k : m - 1)) * 18000 / m, e, at, edge, a = 255, wound;
        e = bl_ease((int32_t)((int64_t)(bl.open - late) * BL_ONE / (BL_ONE - 18000))) >> 8;       /* Q8 */
        at = k * 256 + (bl.slide >> 8) + 256;    /* Q8 rings from the heart */
        edge = BL_HEART + (at * (tuck + ((gap - tuck) * e >> 8)) >> 8);
        r = &bl.now[k];
        if (r->kind != bl.kind && (r->wait = (int16_t)(r->wait - (int)dt)) <= 0)
            bl_petals(r, bl.first + k);
        else
            r->hue = (uint8_t)clampi(r->hue + (int)dt, 0, 255);
        i = bl_nth(bl.first + k);
        r->tint = (int8_t)(i ? (m - 1 - i) * 4 - 6 : 2);
        i = bl.first + k;                        /* each between the petals of the last, a little further round: no grid */
        r->edge = (int16_t)(edge + breath * (e + 40) / 296 * (k + 2) / (m + 1));
        /* wound round each other in the bud, and the youngest a little always */
        wound = 256 - e > (640 - at) / 5 ? 256 - e : (640 - at) / 5;
        r->twist = (int16_t)(wound * 5);
        r->deep = (uint8_t)(255 - (256 - e) * 150 / 256);     /* a bud's outline is nearly round */
        r->turn = (int16_t)((((i & 1) * 512 + i * 57) & 1023) + (256 - e) * (k + 1) * 3 / 8);
        if (k >= (en.live ? BL_NEW : m) || edge > BL_LMAX + 90)
            a = 0;
        else if (en.live && edge > BL_FULL - 10) /* ENDLESS: into the dark, or out of it */
            a = clampi(255 - (edge - BL_FULL + 10) * 255 / gap, 0, 255);
        r->alpha = bl_fade(r->alpha, a, dt);
    }
    /* the green: its points show between the outer petals; round the bud it is most of what there is. ENDLESS has none */
    r = &bl.now[m - 1];
    bl.green = bl_fade(bl.green, en.live ? 0 : 255, dt);
    open = bl_ease(bl.open) >> 8;
    *s = *r;
    s->sepal = 1;
    s->alpha = bl.green;
    s->shape = 2;
    s->ramp = r->ramp & 1u ? FL_R_JADE : FL_R_LIME;
    s->from = r->from & 1u ? FL_R_JADE : FL_R_LIME;
    s->tint = 16;
    s->turn = (int16_t)(r->turn + 512);
    s->edge = (int16_t)(r->edge + 30 + (256 - open) / 8);
    s->deep = (uint8_t)(255 - (256 - open) / 3);
}

static void bl_flower(void)                      /* another chord */
{
    int k, n = 0, m = flo.chord.n <= 1 ? 3 : flo.chord.n <= 3 ? 4 : 5;
    int32_t since = clampi((int32_t)(cu.now - bl.born), 0, 1400);
    bl_ring_t was[BL_LIVE];
    bl.born = cu.now;
    bl.chord = flo.chord;
    bl.kind++;
    if (bl.m && (en.live || (since < 600 && m == bl.m))) {     /* one flower: the colour goes out through it */
        for (k = 0; k < BL_NEW; k++)
            if (bl.now[k].kind == (uint8_t)(bl.kind - 1u))     /* (not the one that still waits for the last) */
                bl.now[k].wait = (int16_t)(k * 55);
        return;
    }
    for (k = 0; k < BL_LIVE; k++)                /* its bud, over the flower there was */
        if (bl.now[k].alpha > 24)
            was[n++] = bl.now[k];
    for (k = BL_OLD - 1; k >= n; k--)
        bl.old[k] = bl.old[k - n];
    memcpy(bl.old, was, (uint32_t)n * sizeof was[0]);
    bl.m = (uint8_t)m;
    bl.first = 0;
    bl.slide = 0;
    bl.vel = 0;
    bl.open = bl.open * (128 - (clampi(since, 600, 1400) - 600) * 64 / 800) >> 8;       /* a half .. a quarter of it stays */
    bl.green = 255;
    for (k = 0; k < BL_NEW; k++) {
        bl_petals(&bl.now[k], k);
        bl.now[k].hue = 255;
        bl.now[k].alpha = k < m ? 255 : 0;
    }
}

static void bl_open(int on)
{
    if (!on && !bl.on)
        return;
    if (on && !bl.on && !bl.iris) {
        bl.serial = ~0u;                         /* (the chord there is opens with it) */
        bl.open = bl.vel = 0;
        memset(bl.old, 0, sizeof bl.old);
        if (!bl.m) {                             /* the first time: a bud in the key's colour */
            fl_chord_t was = flo.chord;
            flo.chord.n = 1;
            flo.chord.note[0] = (uint8_t)(60 + cs.chord.tonic);
            flo.chord.root = cs.chord.tonic;
            flo.chord.quality = FL_Q_MAJOR;
            bl_flower();
            flo.chord = was;
        }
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
#define BL_PACE 1u                               /* 30 MHz: clean on the owner's unit */
#endif
static struct { uint32_t frames, draw_us, send_us, worst_us; uint8_t pace, now; } bl_fps = {.pace = BL_PACE, .now = LCD_BAUD};
static void bl_pace(uint32_t p)
{
    if (bl_fps.now != p)
        lcd_pace(bl_fps.now = (uint8_t)p);
}
static int bl_full(void) { return bl.on && bl.iris > BL_LMAX + 20; }   /* it covers the page: no need to draw that */

static void bl_tick(uint32_t dt)                 /* every frame, after cf_feed_plant */
{
    uint32_t i, sum = 0, left;
    int32_t to, k;
    if (!bl.on && !bl.iris)
        return;
    if (dt > 120u)
        dt = 120u;
    bl.iris = clampi(bl.iris + (bl.on ? 2 : -3) * (int32_t)dt, 0, BL_LMAX + 60);
    if (cu_last_src && (cu_last_serial != bl.serial || cu_last_src != bl.src)) {
        int same = bl.chord.n == flo.chord.n && !memcmp(bl.chord.note, flo.chord.note, flo.chord.n) && bl.open > 0;
        bl.serial = cu_last_serial;
        bl.src = cu_last_src;
        if (!same)
            bl_flower();
    }
    /* the loudness in decibels, as it is heard: 42 dB down it is a bud. (A linear level closed it in the first half
     * second of a long release, and then nothing moved while there was still a lot to hear) */
    to = flo.level > 64 ? flo.level : 64;
    k = 31 - __builtin_clz((uint32_t)to);
    to = (k << 8) + (int32_t)(((uint32_t)to << (31 - k)) >> 23 & 255u) - (9 << 8);     /* Q8 octaves over 512 */
    to = clampi(to * 37, 0, BL_ONE);
    bl.glow += (to / 256 - bl.glow) * (int32_t)dt / 180;
    /* the petals follow it on a spring with no bounce: out in a second and a half, back as the sound goes */
    for (left = dt; left; left -= i) {
        int32_t w = to > bl.open ? 31 : 22;      /* 1 / 10 s */
        i = left > 20u ? 20u : left;
        k = (int32_t)((int64_t)(to - bl.open) * w * w / 100 - (int64_t)bl.vel * 2 * w / 10);
        bl.vel += k * (int32_t)i / 1000;
        bl.open = clampi(bl.open + bl.vel * (int32_t)i / 1000, 0, BL_ONE);
    }
    /* what is under it spreads a little and goes down into the dusk */
    for (i = 0; i < BL_OLD; i++)
        if (bl.old[i].alpha) {
            int32_t f = (int32_t)dt * 255 / 2200 + 1;
            f = f > bl.old[i].alpha ? bl.old[i].alpha : f;
            bl.old[i].edge = (int16_t)(bl.old[i].edge + (f * bl.old[i].alpha + 512) / 1024);
            bl.old[i].alpha = (uint8_t)(bl.old[i].alpha - f);
        }
    /* ENDLESS: a flower an octave, only while there is something to hear */
    bl.slide += (int32_t)((int64_t)bl.speed * bl.m * (bl.open >> 6) * (int32_t)dt * 64 / (100 * 1000 * (int32_t)EN_OCT_S));
    if (!en.live)                                /* (landed: on to the next whole ring) */
        bl.slide += bl.slide ? (bl.slide > BL_ONE / 2 ? 1 : -1) * clampi((int32_t)dt * 40, 0, bl.slide > BL_ONE / 2 ? BL_ONE - bl.slide : bl.slide) : 0;
    while (bl.slide >= BL_ONE) {                 /* a ring is born in the heart */
        bl.slide -= BL_ONE;
        bl.first--;
        for (k = BL_NEW - 1; k; k--)
            bl.now[k] = bl.now[k - 1];
        bl_petals(&bl.now[0], bl.first);
        bl.now[0].hue = bl.now[0].alpha = 255;
    }
    while (bl.slide < 0) {                       /* .. goes back into it, and one comes in from the dark */
        bl.slide += BL_ONE;
        bl.first++;
        for (k = 0; k < BL_NEW - 1; k++)
            bl.now[k] = bl.now[k + 1];
        bl_petals(&bl.now[k], bl.first + k);
        bl.now[k].hue = 255;
        bl.now[k].alpha = 0;
    }
    bl.yaw += (int32_t)dt * (bl.open >> 8) / 110 * (bl.speed < 0 ? -1 : 1);      /* a turn in two minutes, asleep none */
    bl_place(dt);
    for (i = 0; i < 12u; i++)
        sum += flo.pulse_n[i];
    if (sum != bl.pulses) {                      /* a note: a mote, and the ring of light if none is on its way */
        uint32_t new_n = sum - bl.pulses > 3u ? 3u : sum - bl.pulses;
        bl.pulses = sum;
        for (i = 0; i < new_n; i++) {
            bl_mote_t *p = &bl.mote[bl.im++ % BL_MOTES];
            p->born = cu.now | 1u;
            p->a = (int16_t)((bl.im * 397u + (cu.now >> 3)) & 1023u);
            p->way = (uint8_t)(bl.im * 73u);
            p->ramp = bl.now[0].ramp;
        }
        if (!bl.wave)
            bl.wave = 150 << 4;
    }
    if (bl.wave && (bl.wave += (int32_t)dt * 11) > (BL_FULL + 60) << 4)
        bl.wave = 0;
}

/* The keys: the chord's notes stay lit all over the keyboard and go out with the flower; in ENDLESS they climb (or
 * fall) along it, where they sound */
static void bl_leds(uint8_t *lit, uint8_t *mid, uint8_t *dim, uint8_t *faint)
{
    int32_t k, i, best;
    if (!bl.on)
        return;
    for (k = 0; k < CF_NKEYS; k++) {
        /* the copies' slide past the real pitch, 1/256 semitones, an octave round */
        int32_t off = en.live ? (int32_t)(((uint64_t)(en.at + 0x80000000u) * 36u * 256u) >> 32) : 0;
        for (i = 0, best = 999; i < bl.chord.n && i < 8; i++) {
            int32_t d = ((k + 53) * 256 - bl.chord.note[i] * 256 - off) % 3072;
            d = d < 0 ? d + 3072 : d;
            d = d > 1536 ? 3072 - d : d;
            best = d < best ? d : best;
        }
        i = (bl.open >> 8) * (256 - (best > 256 ? 256 : best)) >> 8;            /* 0 .. 256 */
        if (i > 24)
            cf_led(i > 236 && en.live ? lit : i > 150 ? mid : i > 80 ? dim : faint, 14u + (uint32_t)k, 1);
    }
}

/* The picture. A pixel is in the topmost ring whose edge is outside it. A petal is light at its rim and goes down into
 * the shade of the one above. A picture has its own colours, made anew each frame: seven tones a ring, and sixteen of
 * night from the flower's glow to black. What fades is mixed with the night behind it, pixel by pixel */
#define BL_TONES 8                               /* (seven used) */
#define BL_NIGHT ((BL_LIVE + BL_OLD) * BL_TONES) /* 192: the colours after the rings' */
#define BL_CORE (BL_NIGHT + 16)
#define BL_STAMEN (BL_CORE + 1)
#define BL_SPOT (BL_CORE + 2)
#define BL_DOTS 7
_Static_assert(BL_SPOT + BL_STARS + BL_MOTES <= 256, "a picture's colours in a byte");
typedef struct {
    struct { const uint8_t *shape; int32_t edge, tone, twist; uint16_t petals, turn; uint8_t sepal, deep, c, dim; } rc[BL_LIVE + BL_OLD];
    struct { int8_t x, y; } spot[BL_STARS + BL_MOTES], dot[BL_DOTS];    /* stars, motes, stamens: double pixels */
    int32_t core, rim, fall;
    int8_t light[(BL_LMAX >> 2) + 24];
    uint8_t first[(BL_LMAX >> 3) + 4], last[(BL_LMAX >> 3) + 4];
    uint8_t idx[256];                            /* the nearest of the page's colours (the iris, over the page) */
    uint32_t rgb[256];                           /* RGB565, its green 16 bits up: two can be mixed in one go */
} bl_frame_t;
static bl_frame_t bl_f CF_SPARE;

static uint32_t bl_mix(uint32_t a, uint32_t b, int32_t w)      /* 0xRRGGBB, w 0 .. 256 of b */
{
    uint32_t p = ((a & 0xff00ffu) * (uint32_t)(256 - w) + (b & 0xff00ffu) * (uint32_t)w) >> 8 & 0xff00ffu;
    return p | (((a & 0xff00u) * (uint32_t)(256 - w) + (b & 0xff00u) * (uint32_t)w) >> 8 & 0xff00u);
}
static uint32_t bl_rgb(uint8_t c)                /* one of the page's colours */
{
    uint32_t v = fb_lut[c];
    v = (v >> 8 | v << 8) & 0xffffu;
    return (v >> 11) * 0x21u >> 2 << 16 | (v >> 5 & 63u) * 0x41u >> 4 << 8 | (v & 31u) * 0x21u >> 2;
}
static void bl_ink(bl_frame_t *f, int i, uint32_t c, uint8_t idx)
{
    uint32_t v = (c >> 8 & 0xF800u) | (c >> 5 & 0x07E0u) | (c >> 3 & 0x001Fu);
    f->rgb[i] = (v | v << 16) & 0x07E0F81Fu;
    f->idx[i] = idx;
}
static uint32_t bl_tone(uint8_t ramp, int j)     /* 0 light .. 6 dark: a ramp's four, and between them */
{
    uint32_t c = bl_rgb(FL_C(ramp, j >> 1));
    return j & 1 ? bl_mix(c, bl_rgb(FL_C(ramp, (j >> 1) + 1)), 128) : c;
}
static void bl_prepare(bl_frame_t *f)
{
    int i, j, n = 0;
    int32_t asleep = (BL_ONE - bl.open) >> 8;    /* 256: a bud */
    uint32_t night = bl_rgb(FL_L1), sky = bl_rgb(FL_L2), black = bl_rgb(FL_BG), c;
    for (i = 0; i < BL_LIVE + BL_OLD; i++) {
        const bl_ring_t *r = i < BL_LIVE ? &bl.now[i] : &bl.old[i - BL_LIVE];
        int32_t a = r->alpha;
        if (a < 6)
            continue;
        f->rc[n].shape = bl_shape[r->shape];
        f->rc[n].edge = r->edge;
        f->rc[n].petals = r->petals;
        f->rc[n].twist = r->twist;
        f->rc[n].deep = r->deep;
        f->rc[n].turn = (uint16_t)(r->turn + (bl.yaw >> 8) * r->petals);
        f->rc[n].sepal = r->sepal;
        f->rc[n].tone = r->tint + (asleep * 11 >> 8);
        f->rc[n].c = (uint8_t)(n * BL_TONES);
        if (i >= BL_LIVE)                        /* under another: at once in its shade */
            a = a * 180 >> 8;
        f->rc[n].dim = (uint8_t)(32 - ((a + 4) >> 3));
        for (j = 0; j < 7; j++) {
            c = bl_tone(r->ramp, j);
            if (r->hue < 255)
                c = bl_mix(bl_tone(r->from, j), c, r->hue);
            bl_ink(f, n * BL_TONES + j, bl_mix(c, night, asleep / 5), a > 100 ? FL_C(r->ramp, j >> 1) : FL_L2);
        }
        n++;
    }
    for (i = 0; i < 16; i++)                     /* the night, 0 in the corners .. 15 at the petals */
        bl_ink(f, BL_NIGHT + i, i < 7 ? bl_mix(black, night, i * 256 / 7) : bl_mix(night, sky, (i - 7) * (70 + bl.glow * 11 / 16) / 8),
               i < 3 ? FL_BG : i < 7 ? FL_L0 : i < 11 ? FL_L1 : FL_L2);
    for (i = 0; i < (int)sizeof f->first; i++) { /* which rings a radius can be in: 8 at a time */
        int32_t l = i << 3;
        f->first[i] = 255;
        f->last[i] = 0;
        for (j = 0; j < n; j++)
            if (f->rc[j].edge > l) {
                if (f->first[i] == 255u)
                    f->first[i] = (uint8_t)j;
                f->last[i] = (uint8_t)j;
            }
    }
    for (i = 0; i < (int)sizeof f->light; i++) { /* the ring of light: soft, and fainter as it goes */
        int32_t d = bl.wave ? (i << 2) - (bl.wave >> 4) : 999;
        d = d < 0 ? -d / 2 : d;
        f->light[i] = (int8_t)(d < 60 ? (60 - d) * (15 - (bl.wave >> 4) / 70) / 60 : 0);
    }
    f->core = 40 + bl.open / 540;
    i = bl.now[0].ramp == FL_R_FIRE || bl.now[0].ramp == FL_R_COPPER ? FL_C(FL_R_SAND, 0) : FL_C(FL_R_FIRE, 0);
    bl_ink(f, BL_CORE, bl_mix(bl_rgb((uint8_t)i), bl_rgb(FL_C(bl.now[0].ramp, 2)), asleep * 3 / 4), (uint8_t)i);
    bl_ink(f, BL_STAMEN, bl_rgb((uint8_t)i), (uint8_t)i);
    for (i = 0; i < BL_DOTS; i++) {              /* the stamens: the last to come, the first to go */
        int32_t a = i * 1024 / BL_DOTS + (bl.yaw >> 8), q = (bl.open - 46000) / 76;    /* .. 256 */
        int32_t w = 5 * 256 + (q * 180 >> 8);
        f->dot[i].y = -1;
        if (q > 0 && !en.live) {
            f->dot[i].x = (int8_t)(60 + ((fl_fcos(a) * w >> 14) >> 8));
            f->dot[i].y = (int8_t)(60 + ((fl_fsin(a) * w >> 14) >> 8));
        }
    }
    f->rim = clampi(bl.now[bl.m - 1].edge, BL_HEART, BL_FULL + 30) - 60;         /* where its glow on the night begins, and how fast it goes */
    f->fall = 240 * 256 / (BL_LMAX + 6 - f->rim);
    for (i = 0; i < BL_STARS; i++) {             /* eight seconds: it comes and goes */
        uint32_t h = (uint32_t)(i + 3) * 2654435761u;
        int32_t t = (int32_t)((cu.now >> 3) + (h >> 12)) & 1023;
        f->spot[i].x = (int8_t)(h >> 8 & 127u);
        f->spot[i].y = (int8_t)(h >> 24 & 127u);
        t = 56 + ((16384 - fl_fcos(t)) * (60 + (int32_t)(h >> 16 & 63u)) >> 15);
        bl_ink(f, BL_SPOT + i, bl_mix(black, bl_rgb(FL_INK), t), t > 110 ? FL_INK3 : FL_L3);
    }
    for (; i < BL_STARS + BL_MOTES; i++) {
        const bl_mote_t *p = &bl.mote[i - BL_STARS];
        uint32_t age = cu.now - p->born, life = 3400u + p->way * 7u;
        f->spot[i].y = -1;
        if (p->born && age < life) {
            int32_t e = (int32_t)(age * 256u / life), q = 256 - e, r = 12 + (44 * (65536 - q * q) >> 16);
            int32_t a = p->a + (p->way & 1u ? e : -e) / 3;
            f->spot[i].x = (int8_t)clampi(60 + (fl_fcos(a) * r >> 14), 0, 119);
            f->spot[i].y = (int8_t)clampi(60 + (fl_fsin(a) * r >> 14) - (e >> 5), 0, 119);
            c = bl_mix(bl_rgb(FL_INK), bl_rgb(FL_C(p->ramp, 0)), clampi(e * 3, 0, 256));
            bl_ink(f, BL_SPOT + i, bl_mix(night, c, clampi(q * 2, 0, 256)), FL_C(p->ramp, 0));
        }
    }
}
/* one row of double pixels, y 0 .. 119: numbers in the frame's colours, and (rgb, may be 0) the colours, mixed */
static void bl_row(const bl_frame_t *f, int y, uint8_t *out, uint32_t *rgb)
{
    static const uint8_t BAY[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    int qy = y < BL_Q ? BL_Q - 1 - y : y - BL_Q, i, j, x;
    const uint16_t *pr = bl_rad + qy * BL_Q;
    const uint8_t *pa = bl_ang + qy * BL_Q, *bay = BAY[y & 3];
    for (x = 0; x < 2 * BL_Q; x++) {
        int qx = x < BL_Q ? BL_Q - 1 - x : x - BL_Q, last;
        int32_t l = pr[qx], a = pa[qx], in = 0, v, b = bay[x & 3], dim = 0;
        uint32_t p = 0, c;
        if (l < f->core) {
            out[x] = BL_CORE;
            c = f->rgb[BL_CORE];
            goto put;
        }
        a = y >= BL_Q ? (x >= BL_Q ? a : 511 - a) : (x >= BL_Q ? 1023 - a : 512 + a);
        for (j = f->first[l >> 3], last = f->last[l >> 3]; j <= last; j++) {
            in = f->rc[j].edge - l;
            if (in <= 0)
                continue;
            p = (uint32_t)(a * f->rc[j].petals + f->rc[j].turn + (in * f->rc[j].twist >> 8)) & 1023u;
            p = (p > 511u ? 1023u - p : p) >> 2;
            in -= f->rc[j].shape[p] * f->rc[j].deep >> 8;
            if (in > 0)
                break;
        }
        c = 0;
        if (j > last || (dim = f->rc[j].dim)) {  /* the night: the flower's glow, dusk, black in the corners */
            v = l > f->rim ? 240 - ((l - f->rim) * f->fall >> 8) : 240;
            v = BL_NIGHT + ((v < 0 ? 0 : v) + b) / 16;
            c = f->rgb[v];
            out[x] = (uint8_t)v;
        }
        if (j <= last) {
            v = f->rc[j].tone - f->light[l >> 2];
            if (in < 7)
                v += 46 - in * 5;                /* its outline, softer inwards */
            else {
                v += 8 + in * 3 / 16;
                if (p < 8u && in > 22)
                    v -= f->rc[j].sepal ? 6 : 10;        /* the vein */
                else if (p > 96u)
                    v += (int32_t)(p - 96u) / 3;
            }
            v = (v * 2 + (b >> 1) + 5) >> 4;
            v = f->rc[j].c + (v < 0 ? 0 : v > 6 ? 6 : v);
            out[x] = (uint8_t)v;
            c = dim ? (f->rgb[v] * (uint32_t)(32 - dim) + c * (uint32_t)dim) >> 5 & 0x07E0F81Fu : f->rgb[v];
        }
put:
        if (rgb)
            rgb[x] = c;
    }
    for (i = 0; i < BL_DOTS; i++)
        if (f->dot[i].y == y) {
            out[f->dot[i].x] = BL_STAMEN;
            if (rgb)
                rgb[f->dot[i].x] = f->rgb[BL_STAMEN];
        }
    for (i = 0; i < BL_STARS + BL_MOTES; i++)
        if (f->spot[i].y == y && f->spot[i].x < 2 * BL_Q &&
            (i >= BL_STARS || (out[f->spot[i].x] >= BL_NIGHT && out[f->spot[i].x] < BL_NIGHT + 12))) {
            out[f->spot[i].x] = (uint8_t)(BL_SPOT + i);
            if (rgb)
                rgb[f->spot[i].x] = f->rgb[BL_SPOT + i];
        }
}

static void bl_draw(void)                        /* over the page in the framebuffer, inside its iris */
{
    uint8_t row[2 * BL_Q];
    int x, y;
    bl_prepare(&bl_f);
    for (y = 0; y < 2 * BL_Q; y++) {
        const uint16_t *pr = bl_rad + (y < BL_Q ? BL_Q - 1 - y : y - BL_Q) * BL_Q;
        uint8_t *d = fb + 2 * y * FB_W;
        bl_row(&bl_f, y, row, 0);
        for (x = 0; x < 2 * BL_Q; x++, d += 2) {
            int32_t l = pr[x < BL_Q ? BL_Q - 1 - x : x - BL_Q];
            if (l <= bl.iris)
                d[0] = d[1] = d[FB_W] = d[FB_W + 1] = bl.iris <= BL_LMAX && l > bl.iris - 14 ? FL_INK : bl_f.idx[row[x]];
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
    uint8_t row[2 * BL_Q];
    uint32_t rgb[2 * BL_Q];
    uint32_t which = 0, t = fm1_ticks(), wait = 0, t0 = t;
    int x, y;
    bl_prepare(&bl_f);
    for (y = 0; y < 2 * BL_Q; y++) {
        uint32_t *px = (uint32_t *)(void *)fb + which * (BL_STRIP * 240u), *d = px + y % BL_STRIP * 240;
        bl_row(&bl_f, y, row, rgb);
        for (x = 0; x < 2 * BL_Q; x++) {
            uint32_t c = (rgb[x] | rgb[x] >> 16) & 0xffffu;
            c = (c >> 8 | c << 8) & 0xffffu;     /* (the panel's order) */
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
