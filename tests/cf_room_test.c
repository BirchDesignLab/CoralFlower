/* SPDX-License-Identifier: GPL-3.0-only */
/* THE ROOM (firmware/src/cf_room.h): the real firmware and renderer, the emulator's made-up devices. What must hold:
 * only the chord's notes, the key heard at once, nothing left ringing, no setting touched.
 * cc -std=gnu11 -O1 -g -w -fsanitize=address,undefined -DEMU_WEB -Itools/emu/web/compat -Ibuild/gen \
 *   -Ifirmware/src tests/cf_room_test.c -o build/host/cf_room_test -lm */
#include <stdio.h>
#include <stdlib.h>
#include "../tools/emu/web/emu_web.c"
static unsigned checks, failed, ons, wrong, pitches, vels;
static int held[16][128];
static uint8_t was_note[128], was_vel[128];
#define CHECK(c, m) do { checks++; if (!(c)) { failed++; fprintf(stderr, "FAIL %d %s\n", __LINE__, m); } } while (0)

static int in_chord(unsigned n)
{
    for (unsigned i = 0; i < cfa_k.n; i++)
        if (cfa_k.note[i] % 12u == n % 12u) return 1;
    return 0;
}
static void pump(unsigned ms)
{
    while (ms--) {
        web_step(1);
        while (web_avail() >= 128) web_render(128);
        for (uint32_t p; (p = web_midi_out_take()) != 0;) {
            unsigned st = p >> 8 & 255, n = p >> 16 & 127, v = p >> 24 & 127, ch = st & 15;
            if ((st & 0xf0) == 0x90 && v) {
                held[ch][n] = 1;
                if (ch == 0) {
                    ons++; wrong += !in_chord(n);
                    pitches += !was_note[n]; was_note[n] = 1;
                    vels += !was_vel[v]; was_vel[v] = 1;
                }
            } else if ((st & 0xf0) == 0x80 || (st & 0xf0) == 0x90) held[ch][n] = 0;
        }
    }
}
static void count(void) { ons = wrong = pitches = vels = 0; memset(was_note, 0, sizeof was_note); memset(was_vel, 0, sizeof was_vel); }
static unsigned sounding(void) { unsigned i, n = 0; for (i = 0; i < 128; i++) n += held[0][i]; return n; }
static unsigned strangers(void) { unsigned i, n = 0; for (i = 0; i < 128; i++) n += held[0][i] && !in_chord(i); return n; }
static void press(unsigned b, unsigned ms) { web_buttons(1u << b); pump(ms); web_buttons(0); pump(60); }
static void tapkey(unsigned k) { web_keys(1u << k); pump(60); web_keys(0); pump(60); }

static uint32_t word(unsigned i) { return crb_r32(CRB_OUT + 7u + 5u * i); }
static void report(void)                                     /* 88 ROOM REPORT, as tools/cf_room_stats.py asks for it */
{
    static const uint8_t ask[] = {0x7d, 0x46, 0x4c, 88};
    unsigned i, n = 0;
    CHECK(crb_handle(ask, sizeof ask) && CRB_OUT[5] == 1 && CRB_OUT[6] == 6u + 3u * ROOM_N &&
          crb_n == 8u + 5u * CRB_OUT[6], "88: its size");
    CHECK(word(1) == 1 && word(3) == room.all && word(3) > 9u && word(4) == room.hi && word(5) == room.lo, "88: the room");
    for (i = 0; i < ROOM_N; i++) {
        const room_fly_t *f = &room.fly[i];
        CHECK(word(6 + 3 * i) == ((f->id & 4095u) | (uint32_t)f->note << 12 | (uint32_t)f->hits << 20) &&
              word(7 + 3 * i) == (f->near | (uint32_t)f->level << 16 | (uint32_t)f->heard << 24), "88: a device");
        n += word(8 + 3 * i) < ROOM_AGE_MS;
    }
    CHECK(n == room_sim_n, "88: who is here");
    unsigned oc = cfa_oct(), tones[12] = {0}, seen[128] = {0}, d = 0;
    while (oc < 4u && cfa_k.n * oc < 6u) oc++;
    for (i = 0; i < cfa_k.n * oc; i++) seen[room_place(i, cfa_k.n, oc)]++;
    for (i = 0; i < cfa_k.n * oc; i++) d += seen[i] == 1;
    CHECK(d == cfa_k.n * oc, "every place in the chord is taken once before any is taken twice");
    for (i = 0; i < ROOM_N; i++) if (room.fly[i].id && room.fly[i].hits) tones[room.fly[i].note % 12u]++;
    for (i = d = 0; i < cfa_k.n; i++) d += tones[cfa_k.note[i] % 12u] != 0;
    CHECK(d == cfa_k.n, "each note of the chord has somebody");
}
int main(void)
{
    cf_arp_t arp;
    uint32_t hash;
    web_boot(); pump(1800);
    cs.arp.mode = CF_ARP_DOWN; cf_send_config(); pump(50);
    arp = cs.arp; hash = cfs_current_hash();

    press(EMU_B_ARP, 80);
    CHECK(!cu_room && cu.scr == SCR_ARP, "a tap opens the ARP page, not the room");
    press(EMU_B_ARP, 900);
    CHECK(cu_room && room.open && cu.scr == SCR_HOME && cfa_k.on, "held: the room is open, on HOME");
    CHECK(!memcmp(&arp, &cs.arp, sizeof arp) && !cu.arp_on && cfs_current_hash() == hash, "no setting moved");
    pump(2500);
    CHECK(!ons && !sounding(), "nobody plays while no chord is held");

    tapkey(20);                                              /* a chord type, latched (Top + Lock) */
    count(); web_keys(1u << 7); pump(45);
    CHECK(ons >= 1 && sounding() >= 1, "the key itself is heard at once");
    CHECK(cfa_k.n >= 3, "a chord");
    pump(5000);
    printf("room: %u notes in 5 s, %u pitches, %u loudnesses\n", ons, pitches, vels);
    CHECK(ons >= 10 && pitches >= 4 && vels >= 4, "the room plays, high and low, near and far");
    CHECK(!wrong, "only the chord's notes");
    CHECK(sounding() <= ROOM_RING, "no more than ROOM_RING ring");
    report();

    web_keys(1u << 7 | 1u << 9); pump(20); web_keys(1u << 9); pump(180);
    CHECK(!strangers(), "another chord: the last one's notes are let go");
    count(); pump(3000);
    CHECK(ons >= 6 && !wrong, "the room follows the chord");
    web_keys(0); pump(150);
    CHECK(!sounding(), "keys up: silence");

    cs.arp.latch = 1; cf_send_config(); count(); tapkey(7); pump(2500);
    CHECK(ons >= 6 && !wrong, "LATCH: the room goes on alone");
    press(EMU_B_ARP, 900); pump(150);
    CHECK(!cu_room && !room.open && !cfa_k.on, "held again: shut, the arpeggiator off as it was");
    CHECK(!sounding(), "shut: nothing rings on");
    cs.arp.latch = 0; cf_send_config(); pump(50);
    CHECK(!memcmp(&arp, &cs.arp, sizeof arp) && cfs_current_hash() == hash, "the settings as they were");

    cu.arp_on = 1; cf_send_config(); web_keys(1u << 7); pump(400);      /* over a running arpeggio, and back to it */
    press(EMU_B_ARP, 900); pump(1200);
    CHECK(cu_room && cfa_mode() == CF_ARP_ROOM && !strangers(), "over a running arpeggio");
    cfa_at = &cfa_sq[0]; CHECK(cfa_mode() == CF_ARP_DOWN, "a pattern's own arpeggio never becomes the room"); cfa_at = &cfa_k;
    press(EMU_B_ARP, 80); web_enc(EMU_E_K2, 1); pump(100);
    CHECK(!cu_room && cfa_k.on && cfa_mode() == cs.arp.mode, "MODE turned: back to the arpeggiator");
    pump(1500); CHECK(sounding() <= 1, "which plays one note at a time");
    web_keys(0); pump(200); CHECK(!sounding(), "and stops");
    cu.arp_on = 0; cs.arp = arp; cf_send_config(); press(EMU_B_HOME, 60);

    press(EMU_B_ARP, 900); press(EMU_B_PLAY, 60); pump(500);             /* on the beat */
    count(); web_keys(1u << 7); pump(4000);
    CHECK(ons >= 6 && !wrong, "locked to the beat");
    web_keys(0); pump(150); CHECK(!sounding(), "and quiet after it");
    press(EMU_B_PLAY, 60);

    count(); web_keys(1u << 18); pump(4000);                             /* the highest white keys */
    CHECK(ons >= 6 && !wrong, "a high chord");
    for (unsigned i = ROOM_TOP + 1; i < 128; i++) CHECK(!was_note[i], "nothing shriller than ROOM_TOP");
    web_keys(0); pump(150);
    room_sim_n = 0; pump(ROOM_AGE_MS + 500);                             /* nobody around */
    count(); web_keys(1u << 7); pump(2500);
    CHECK(ons == 1 && !wrong, "an empty room: the key's own note, once");
    web_keys(0); pump(150); CHECK(!sounding(), "let go");
    room_sim_n = ROOM_N + 8u; pump(3000);                                /* a crowd */
    count(); web_keys(1u << 7); pump(4000);
    printf("crowd: %u notes in 4 s, %u pitches\n", ons, pitches);
    CHECK(ons >= 16 && ons <= 34 && !wrong, "a crowd fills the steps and no more");
    web_keys(0); pump(150); CHECK(!sounding(), "all quiet");

    printf("cf_room: %u checks, %u failed\n", checks, failed);
    return failed != 0;
}
