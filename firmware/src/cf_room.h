/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 CoralFlower contributors */
/* THE ROOM: the Bluetooth devices around the FM-1 play the chord you hold.
 *
 * Every phone, earbud, watch, TV and beacon nearby says "I am here" a few times a second (a BLE advertisement). With
 * the room open the radio only listens for that. Each device is a firefly: it has one place in your chord, always the
 * same one, and it plays when it is heard. Near is loud, far is soft. Nothing is sent, connected to, named or kept: a
 * device is a hash of its address in RAM, gone when the room closes.
 *
 * Three contexts share the table, each field with one writer:
 *   the BLE RX interrupt   cf_room_heard: who was heard, how strong
 *   the audio interrupt    cf_arp.c room_step: who plays, on the arpeggiator's steps (so it is always in time)
 *   the main loop          reads it for the screen (cf_screens.c draw_room)
 * The audio interrupt preempts the radio's: id is 0 while an entry is being rewritten. */
#ifndef CF_ROOM_H
#define CF_ROOM_H
#include <stdint.h>

#define ROOM_N 16u                /* fireflies: a full room keeps its nearest ones */
#define ROOM_RING 6u              /* notes ringing at once */
#define ROOM_AGE_MS 9000u         /* not heard for this long: gone */
#define ROOM_TOP 88u              /* the highest note it adds above the chord: E6 */
#define ROOM_LATE_MS 900u         /* heard, but its step never came: too late to play */
#define ROOM_SPAN (10u << 6)      /* the least near-to-far range, so two devices side by side sound alike */

typedef struct {
    volatile uint32_t id;         /* the address's hash, 0: free */
    uint32_t seen_ms;
    uint16_t near;                /* signal strength, smoothed, Q6: only its order means anything (ble_scan.h) */
    volatile uint8_t heard;       /* bumped at each advertisement */
    uint8_t level;                /* 0 far .. 127 the nearest here */
    uint8_t played, rest;         /* the audio side: `heard` when it last played, the steps it sits out */
    uint8_t hits, note;           /* .. for the screen: bumped as it plays, what it played */
} room_fly_t;

static struct {
    volatile uint8_t open;
    uint16_t lo, hi;              /* the room's weakest and strongest, Q6; they close in slowly */
    uint32_t all;                 /* advertisements heard, from anybody (cf_backup.c 88 ROOM REPORT) */
    uint32_t due[ROOM_RING];      /* cf_now_ms when each ringing note is let go */
    room_fly_t fly[ROOM_N];
} room __attribute__((section(".pool")));

static void room_reset(void)      /* closed only: nobody else writes then */
{
    uint32_t i;
    for (i = 0; i < ROOM_N; i++) {
        room.fly[i].id = 0;
        room.fly[i].hits = 0;
    }
    room.lo = 0xFFFFu;
    room.hi = 0;
    room.all = 0;
}
static int room_here(const room_fly_t *f, uint32_t now) { return f->id && now - f->seen_ms < ROOM_AGE_MS; }

/* BLE RX interrupt: one advertisement (header 2, AdvA 6, data), its RSSI word (0: none). 1: the room took it */
static int cf_room_heard(const uint8_t *pdu, uint32_t len, uint16_t rssi)
{
    uint32_t type = pdu[0] & 15u, h = 2166136261u, now = fm1_ms, i, k = ROOM_N, weak = 0xFFFFFFFFu, s, span;
    room_fly_t *f;
    if (!room.open)
        return 0;
    if (len < 8u || (type != 0u && type != 2u && type != 6u))   /* ADV_IND, ADV_NONCONN_IND, ADV_SCAN_IND */
        return 1;
    room.all++;
    for (i = 2; i < 8u; i++)
        h = (h ^ pdu[i]) * 16777619u;
    h ^= h >> 15;
    h = h ? h : 1u;
    s = rssi ? (255u - ((rssi & 63u) + (rssi >> 8 & 63u))) << 6 : 190u << 6;   /* (ble_scan_strength) */
    for (i = 0; i < ROOM_N; i++)
        if (room.fly[i].id == h)
            break;
    if (i == ROOM_N) {                            /* new here: a free place, else the weakest one's if it is nearer */
        for (i = 0; i < ROOM_N && weak; i++) {
            uint32_t w = room_here(&room.fly[i], now) ? room.fly[i].near : 0u;
            if (w < weak) {
                weak = w;
                k = i;
            }
        }
        if (weak && s < weak + (4u << 6))         /* (clearly nearer: two alike must not keep swapping) */
            return 1;
        f = &room.fly[k];
        f->id = 0;
        RING_PUBLISH();
        f->near = (uint16_t)s;
        f->played = f->heard;
        f->rest = 0;
        f->seen_ms = now;
        RING_PUBLISH();
        f->id = h;
    } else
        f = &room.fly[i];
    f->near = (uint16_t)((int32_t)f->near + (((int32_t)s - (int32_t)f->near) >> 2));
    f->seen_ms = now;
    if (room.hi) room.hi--;
    if (room.lo < 0xFFFFu) room.lo++;
    if (f->near > room.hi) room.hi = f->near;
    if (f->near < room.lo) room.lo = f->near;
    span = (uint32_t)(room.hi - room.lo) > ROOM_SPAN ? (uint32_t)(room.hi - room.lo) : ROOM_SPAN;
    s = (uint32_t)(room.hi - f->near) * 127u / span;
    f->level = (uint8_t)(s > 127u ? 0u : 127u - s);
    f->heard++;
    return 1;
}
#define BLE_ADV_HOOK(pdu, len, rssi) cf_room_heard(pdu, len, rssi)   /* ble_ll_central.c */
#define BLE_SCAN_QUIET() (room.open)                                  /* .. listen only: no scan requests */

#ifdef CF_EMU                     /* no radio in the emulator: a small made-up room, the same one every time */
#ifndef ROOM_SIM_N
#define ROOM_SIM_N 9u
#endif
static uint32_t room_sim_n = ROOM_SIM_N, room_sim_due[ROOM_N + 8u];
static void room_sim(uint32_t now)
{
    static const uint16_t EVERY[8] = {180, 1285, 417, 990, 152, 760, 2045, 318};
    uint32_t i;
    for (i = 0; i < room_sim_n && i < ROOM_N + 8u; i++) {
        uint8_t pdu[8] = {0, 6, (uint8_t)(i * 37u + 11u), 0x5A, (uint8_t)(i * 91u), 0xC3, (uint8_t)i, 0xC0};
        uint32_t drift = (now / 900u + i * 5u) % 24u;
        if ((int32_t)(now - room_sim_due[i]) < 0)
            continue;
        room_sim_due[i] = now + EVERY[i % 8u] + (now * 7u + i * 13u) % 11u;
        cf_room_heard(pdu, sizeof pdu, (uint16_t)(6u + i * 5u % 40u + (drift < 12u ? drift : 24u - drift)));
    }
}
#endif
#endif
