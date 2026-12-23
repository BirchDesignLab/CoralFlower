/* SPDX-License-Identifier: GPL-3.0-only */
/* ENDLESS (cf_endless.h) and the endless flower (cf_bloom.c) on the real firmware: what the gestures do and leave, the
 * climb's speed, the landing in tune, and a long fall with the sanitizers on.
 * cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -DEMU_WEB -Itools/emu/web/compat -Ibuild/gen \
 *   -Ifirmware/src tests/cf_endless_test.c -o build/host/cf_endless_test -lm */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../tools/emu/web/emu_web.c"
static unsigned checks, failed;
#define CHECK(c, m) do { checks++; if (!(c)) { failed++; fprintf(stderr, "FAIL %d %s\n", __LINE__, m); } } while (0)

static void pump(unsigned ms)
{
    while (ms--) {
        web_step(1);
        while (web_avail() >= 128) web_render(128);
    }
}
static void press(unsigned b, unsigned ms) { web_buttons(1u << b); pump(ms); web_buttons(0); pump(60); }

/* the slide alone: a sine through cf_endless, its strongest pitch by zero crossings of the loudest copy's band */
static double goertzel(const double *x, unsigned n, double f)
{
    double w = 2 * M_PI * f / FS, c = 2 * cos(w), a = 0, b = 0, t;
    for (unsigned i = 0; i < n; i++) { t = x[i] * (.5 - .5 * cos(2 * M_PI * i / n)) + c * a - b; b = a; a = t; }
    return sqrt(a * a + b * b - c * a * b) / n * 4;
}
static void slide(double *out, unsigned n, double hz, uint64_t *at)
{
    static int32_t l[CTL], r[CTL];
    for (unsigned i = 0; i < n; i += CTL) {
        for (unsigned k = 0; k < CTL; k++) l[k] = r[k] = (int32_t)(8000 * sin(2 * M_PI * hz * (double)(*at)++ / FS));
        cf_endless(l, r, CTL);
        for (unsigned k = 0; k < CTL && i + k < n; k++) out[i + k] = l[k];
    }
}
static double loudest(const double *x, unsigned n, double lo, double hi)
{
    double best = 0, f, bf = 0;
    for (f = lo; f < hi; f *= 1.004) { double g = goertzel(x, n, f); if (g > best) best = g, bf = f; }
    for (f = lo = bf / 1.006, hi = bf * 1.006, best = 0; f < hi; f *= 1.0008) { double g = goertzel(x, n, f); if (g > best) best = g, bf = f; }
    return bf;
}
static void dsp(void)
{
    static double x[1 << 14];
    uint64_t at = 0;
    unsigned n = 1 << 14, i, s;
    double f0, f1, peak = 0, was;
    memset(&en, 0, sizeof en);
    slide(x, n, 440, &at);
    CHECK(fabs(goertzel(x, n, 440) - 8000) < 80, "off: the mix is untouched");
    for (int way = 1; way >= -1; way -= 2) {
        en.dir = (int8_t)way;
        slide(x, n, 440, &at);
        slide(x, n, 440, &at);
        f0 = loudest(x, n, 300, 640);
        for (i = 0; i < 4; i++) slide(x, n, 440, &at);
        f1 = loudest(x, n, way > 0 ? f0 : f0 * .8, way > 0 ? f0 * 1.25 : f0);
        printf("%s: %.0f cents a second\n", way > 0 ? "up" : "down", 1200 * log2(f1 / f0) / (4.0 * n / FS));
        CHECK(fabs(1200 * log2(f1 / f0) / (4.0 * n / FS) - way * 1200. / EN_OCT_S) < 14, "an octave in EN_OCT_S seconds");
        for (s = 0; s < 40; s++) {               /* on and on: as loud, never past the path's ends */
            slide(x, n, 440, &at);
            for (i = 1, was = x[0]; i < n; was = x[i++]) { peak = fmax(peak, fabs(x[i])); if (fabs(x[i] - was) > 2600) break; }
            CHECK(i == n, "no clicks");
        }
        en.dir = 0;
        for (s = 0; s < 40 && en.live; s++) slide(x, n, 440, &at);
        CHECK(!en.live, "let go: it comes home");
        slide(x, n, 440, &at);
        CHECK(fabs(goertzel(x, n, 440) - 8000) < 80 && !en.wet, "home: the mix, untouched, in tune");
    }
    printf("loudest %.0f of 8000 in\n", peak);
    CHECK(peak < 16000 && peak > 6000, "about as loud as what it slides");
}

/* one long chord: out in its time, never back while it sounds, and home with the sound, never out again */
static void bloom(void)
{
    int32_t was, top, i, edge, turned = 0, half = 0;
    web_keys(0); pump(9000);
    CHECK(bl.open < BL_ONE / 50, "silence: a bud");
    edge = bl.now[bl.m - 1].edge;
    CHECK(edge > BL_BUD - 60 && edge < BL_BUD + 40, "a bud's size");
    web_keys(1u << 2); pump(120);
    for (i = 0, was = bl.open; i < 60; i++, was = bl.open) {
        pump(40);
        turned += bl.open < was - 64;
        if (!half && bl.open > BL_ONE / 2) half = 120 + 40 * (i + 1);
    }
    CHECK(!turned, "it opens, and does not turn back");
    CHECK(half > 300 && half < 1100, "half open in its time");
    CHECK(bl.open > BL_ONE * 9 / 10 && bl.now[bl.m - 1].edge > BL_FULL - 40, "held: quite open");
    top = bl.open;
    web_keys(0); pump(300);
    CHECK(bl.open > top / 2, "let go: it does not snap shut");
    for (i = turned = half = 0, was = bl.open; i < 220; i++, was = bl.open) {
        pump(40);
        turned += bl.open > was + 64;
        if (!half && bl.open < BL_ONE / 2) half = 300 + 40 * (i + 1);
    }
    CHECK(!turned, "it folds, and does not open again");
    CHECK(half > 700 && bl.open < BL_ONE / 50, "with the sound, down to a bud");
    printf("folds by half in %d ms\n", (int)half);
    for (i = 0; i < 24; i++) { web_keys(1u << (i * 5 % 12)); pump(170); }
    CHECK(bl.open > BL_ONE / 2, "played fast: it opens all the same");
    web_keys(1u << 7); pump(1500);
}

int main(void)
{
    uint32_t hash;
    int oct, i;
    dsp();
    web_boot(); pump(1800);
    hash = cfs_current_hash(); oct = cs.chord.octave;
    CHECK(!bl.on && !en.dir && !en.live, "shut at power-on");
    press(EMU_B_OCTUP, 80); CHECK(cs.chord.octave == oct + 1 && !en.dir && !bl.on, "a tap: an octave, as ever");
    press(EMU_B_OCTDN, 80); CHECK(cs.chord.octave == oct && !en.dir, "and back");
    pump(1200);
    press(EMU_B_HOME, 60); pump(600); CHECK(bl.on && bl_full(), "HOME on HOME: the flower, the whole screen");
    web_keys(1u << 7); pump(1500);
    CHECK(bl.chord.n && bl.now[0].petals >= 5 && bl.now[bl.m - 1].alpha == 255 && bl.now[bl.m - 1].hue == 255, "rings of the chord played");
    bloom();
    {                                            /* the strips past the framebuffer: the picture the framebuffer has */
        static uint16_t a[240 * 240];
        uint8_t row[120];
        uint32_t rgb[120];
        long d = 0;
        int x, y, off = 0;
        bl_stream(); memcpy(a, emu_hal.lcd, sizeof a);
        for (y = 0; y < 240; y++) {
            bl_row(&bl_f, y / 2, row, rgb);
            for (x = 0; x < 240; x++) {
                uint32_t c = (rgb[x / 2] | rgb[x / 2] >> 16) & 0xffffu;
                off += a[y * 240 + x] != (uint16_t)c && a[y * 240 + x] != (uint16_t)(c >> 8 | c << 8);
            }
        }
        CHECK(!off, "in strips: every row where it belongs");
        bl_page(); CHECK(!bl_dirty && fb_full, "the framebuffer comes back"); bl_draw(); cf_present();
        for (x = 0; x < 240 * 240; x++) {        /* (through the iris: the nearest of the page's colours) */
            uint16_t p = a[x], q = emu_hal.lcd[x];
            p = (uint16_t)(p >> 8 | p << 8); q = (uint16_t)(q >> 8 | q << 8);
            d += abs((p >> 5 & 63) - (q >> 5 & 63));
        }
        printf("the iris's colours: %.1f of 63 off\n", d / 57600.);
        CHECK(d < 57600 * 3, "strips and framebuffer: about one picture");
    }
    press(EMU_B_HOME, 60); pump(600); CHECK(!bl.on && !bl.iris && cu.scr == SCR_HOME, "HOME again: the page");
    press(EMU_B_OCTUP, 700);
    CHECK(en.dir == 1 && bl.on && cs.chord.octave == oct, "OCT+ held: up for ever, and no octave");
    pump(3000); CHECK(en.live && en.wet > 32000, "it plays");
    press(EMU_B_PLAY, 60); CHECK(bl.on, "PLAY leaves the flower"); press(EMU_B_PLAY, 60);
    press(EMU_B_OCTDN, 60); CHECK(!en.dir && cs.chord.octave == oct, "a tap of either: it lands, and no octave");
    pump(4000); CHECK(!en.live, "home");
    web_enc(EMU_E_K2, 0); press(EMU_B_ENV, 60); CHECK(!bl.on && cu.scr == SCR_ENV, "another button: its page");
    press(EMU_B_OCTUP, 700); CHECK(!en.dir && cs.chord.octave == oct + 1, "held elsewhere than HOME: an octave only");
    press(EMU_B_OCTDN, 60); press(EMU_B_HOME, 60);
    press(EMU_B_OCTDN, 700); CHECK(en.dir == -1 && cs.chord.octave == oct, "OCT- held: down");
    for (i = 0; i < 12; i++) { web_keys(1u << (i * 5 % 12)); pump(450); }        /* chords on a long way down */
    web_keys(1u << 7); pump(400); i = bl.first; pump(6000);
    CHECK(bl.first > i && bl.slide >= 0 && bl.slide < BL_ONE, "down: petals go back into the heart");
    web_buttons(1u << EMU_B_OCTDN | 1u << EMU_B_OCTUP); pump(80); web_buttons(0); pump(80);
    CHECK(!en.dir && !cs.chord.octave, "both: octave 0, and it lands");
    web_keys(0); pump(3500); CHECK(!en.live, "home");
    {
        static const uint8_t ask[] = {0x7d, 0x46, 0x4c, 89}, set[] = {0x7d, 0x46, 0x4c, 89, 2, 2, 3};
        CHECK(crb_handle(ask, sizeof ask) && CRB_OUT[5] == 1 && CRB_OUT[6] == 9 && crb_n == 8u + 45u, "89: its size");
        CHECK(crb_handle(set, sizeof set) && bl_fps.pace == 2 && bl.on && en.dir == 1, "89: the pace, open, up");
        en.dir = 0; bl_open(0); pump(3500);
    }
    CHECK(cs.chord.octave == oct && cfs_current_hash() == hash, "no setting moved");
    printf("cf_endless: %u checks, %u failed\n", checks, failed);
    return failed != 0;
}
