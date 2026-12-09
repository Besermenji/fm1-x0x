/* SPDX-License-Identifier: GPL-3.0-only
 * Framing and INFO / PING adapted from Felucca's editor.c, Copyright (C) 2026 Leo Kuroshita
 * (@kurogedelic), Hugelton Instruments. */
/* X0X's subset of Felucca's editor protocol (web/EDITOR_PROTOCOL.md):
 *   F0 7D 46 4C cmd args.. F7
 * INFO (1) and PING (25). The parameter / preset / track / sample commands are Felucca's
 * instrument and are not answered. */
#define ED_HDR0 0x7D
#define ED_HDR1 0x46
#define ED_HDR2 0x4C
enum { ED_INFO = 1, ED_PING = 25 };
#define ED_GONE0 11                          /* 11..16: 1.6's sample uploads, gone. Refused, so an old tool */
#define ED_GONE1 16                          /* says so at once instead of waiting for a reply */

static uint8_t ed_out[128];                  /* the longest reply: a debug PEEK, 91 bytes */
static uint32_t ed_n;

static void ed_begin(uint32_t cmd)
{
    ed_out[0] = 0xF0;
    ed_out[1] = ED_HDR0;
    ed_out[2] = ED_HDR1;
    ed_out[3] = ED_HDR2;
    ed_out[4] = (uint8_t)cmd;
    ed_n = 5;
}
static void ed_b(uint32_t v)
{
    if (ed_n < sizeof ed_out - 1u)
        ed_out[ed_n++] = (uint8_t)(v & 0x7Fu);
}
static void ed_str(const char *s, uint32_t max)
{
    uint32_t i;
    for (i = 0; s && s[i] && i < max; i++)
        ed_b((uint8_t)s[i] & 0x7Fu);
    ed_b(0);
}
static void ed_send(void)
{
    ed_out[ed_n++] = 0xF7;
    ota_wire_send(ed_out, ed_n);
}

#ifndef X0X_DEBUG
#define X0X_DEBUG 0
#endif
#if X0X_DEBUG
/* development builds only (X0X_DEBUG=1; tools/build.py refuses it in a release): the clock work
 * reads and writes the chip's registers live over USB.
 *   PEEK  40 addr n        -> addr, n words      (n <= 16)
 *   POKE  41 addr value    -> addr, old, new
 *   CLOCK 42 iterations    -> 24 MHz ticks a fixed loop took (IRQs off), C0_TL_CKCNT before, after
 *   CORES 43 off           -> saved (1 ok); sets GLO > 2ND CORE (1 = OFF), saves the settings and restarts
 *   PERFT 44 [1]           -> starts the performance test on its page; with 1, reads it: done, cores, VDC14
 *                             level, then per scenario load x 10 (2 x 7 bits) and peak %
 * A number is 5 x 7 bits, least significant first. Only these ranges, word aligned: an address
 * outside them gets no reply (a stray read of a gated block could fault). */
enum { ED_PEEK = 40, ED_POKE, ED_CLOCK, ED_CORES, ED_PERFT };
static uint8_t ed_restart;                    /* CORES: restart once the reply is out */
#include "fm1_debug.h"
static uint32_t ed_u35(const uint8_t *a)
{
    return (uint32_t)a[0] | (uint32_t)a[1] << 7 | (uint32_t)a[2] << 14 | (uint32_t)a[3] << 21 | (uint32_t)a[4] << 28;
}
static void ed_w35(uint32_t v)
{
    uint32_t k;
    for (k = 0; k < 5u; k++)
        ed_b(v >> (7u * k));
}
static int ed_debug(uint32_t cmd, const uint8_t *a, uint32_t na)
{
    uint32_t addr, i;
#if X0X_DEBUG > 1                                     /* the clock work's timing loop: level 2 (room) */
    if (cmd == ED_CLOCK) {
        uint32_t it, c0, c1;
        if (na < 5u)
            return 0;
        it = ed_u35(a);
        if (!it || it > 50000000u)
            return 0;
        ed_w35(fm1_dbg_clock(it, &c0, &c1));
        ed_w35(c0);
        ed_w35(c1);
        return 1;
    }
#endif
    if (cmd == ED_CORES) {
        if (na < 1u)
            return 0;
        proj.set.one_core = (uint8_t)(a[0] & 1u);
        ed_b(project_save_settings() == 0);
        ed_restart = 1;
        return 1;
    }
    if (cmd == ED_PERFT) {
        if (na >= 1u && a[0] == 1u) {
            ed_b(perf.test >= 0 && perf.phase == 4);
            ed_b(plat_cpu2_on() ? 2u : 1u);
            ed_b(plat_vdc14_level);
            for (i = 0; i < 3u; i++) {
                ed_b(perf.res_load[i]);
                ed_b(perf.res_load[i] >> 7);
                ed_b(perf.res_peak[i]);
            }
            ed_b(plat_sysvdd_level);
            for (; i < PT_NTEST; i++) {             /* (the tests added since: after the rest) */
                ed_b(perf.res_load[i]);
                ed_b(perf.res_load[i] >> 7);
                ed_b(perf.res_peak[i]);
            }
            return 1;
        }
        set_view(V_PERF);
        perf_test_start();
        ed_b(1);
        return 1;
    }
    if (na < 10u)
        return 0;
    addr = ed_u35(a);
    if (cmd == ED_PEEK) {
        uint32_t n = ed_u35(a + 5);
        if (!n || n > 16u || !fm1_dbg_ok(addr, n))
            return 0;
        ed_w35(addr);
        for (i = 0; i < n; i++)
            ed_w35(fm1_dbg_rd(addr + 4u * i));
        return 1;
    }
    if (!fm1_dbg_ok(addr, 1))
        return 0;
    ed_w35(addr);
    ed_w35(fm1_dbg_rd(addr));
    fm1_dbg_wr(addr, ed_u35(a + 5));
    ed_w35(fm1_dbg_rd(addr));
    return 1;
}
#endif

static void ed_handle(const uint8_t *f, uint32_t n)
{
    uint32_t cmd = f[3];
    const uint8_t *a = f + 4;
    uint32_t na = n - 4u;
    ed_begin(cmd);
    switch (cmd) {
    case ED_INFO:
        ed_str("X0X " X0X_VERSION, 24);
        ed_b(0);                                      /* no engines / parameters over this protocol */
        ed_b(0);
        ed_b(0);
        ed_b(NSTEPS);
        ed_b(0);
        ed_b(0);
        break;
    case ED_PING:
        ed_b(0);
        break;
#if X0X_DEBUG
    case ED_PEEK:
    case ED_POKE:
    case ED_CLOCK:
    case ED_CORES:
    case ED_PERFT:
        if (!ed_debug(cmd, a, na))
            return;
        break;
#endif
    default:
        if (cmd < ED_GONE0 || cmd > ED_GONE1)
            return;                                   /* not ours: no reply */
        if (cmd == ED_GONE0 + 4) {                    /* 15, the uploads' list: nothing in it */
            ed_b(0);
            ed_b(0);
        } else {                                      /* the first argument back, then rc 1: refused */
            ed_b(na ? a[0] : 0u);
            ed_b(1);
        }
        break;
    }
    ed_send();
#if X0X_DEBUG
    if (ed_restart) {                                 /* CORES: a clean restart, as an install's */
        fm1_delay_ms(50);
        bootguard.pending = 0;
        bootguard.failed = 0;
        usb_detach();
        fm1_delay_ms(30);
        fm1_reboot();
    }
#endif
}

static void ed_service(void)
{
    const uint8_t *p;
    uint32_t n;
    if (!ota_frame_get(&p, &n) || n < 4u || p[0] != ED_HDR0 || p[1] != ED_HDR1 || p[2] != ED_HDR2)
        return;                                       /* not an editor frame: ota_service() reads it */
    {
        static uint8_t f[64];
        uint32_t k = n > sizeof f ? sizeof f : n, i;
        for (i = 0; i < k; i++)
            f[i] = p[i];
        ota_frame_done();
        ed_handle(f, k);
    }
}
