/* SPDX-License-Identifier: GPL-3.0-only */
/* The engine's output bit for bit: bass303 (and the STAB, PAD, SUB and FM) rendered over scenarios (notes, accents, slides,
 * idle gaps, swept pots, every drive / shape, lite, odd block sizes), each hashed (FNV-1a over
 * the float bits, signed zeros included) and compared with tests/host/dsp_hash.golden. A speed-up that is meant to
 * change no sample must leave every hash as it was.
 *   dsp_hash_test GOLDEN            compare
 *   dsp_hash_test GOLDEN --write    write the hashes (only when the sound is meant to change)
 * With DSP_HASH_BENCH=1 in the environment (macOS) it runs every scenario five times and prints the fewest host
 * instructions each took per sample (the count still varies by a few %: a measure of a speed-up on this machine,
 * not the device's count). clang vectorizes FM's four operator pairs, which the FM-1 cannot: for its figure (#13's
 * budget, fm_held4) build with -fno-vectorize -fno-slp-vectorize. The hashes are the same either way. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#include <libproc.h>
#include <unistd.h>
#endif
#define X0X_DSP_TABLES_DEFINE               /* the tables fxbus.c holds in the firmware */
#include "bass303.h"
#include "stab.h"
#include "sub.h"
#include "fm.h"

#define NB 256
static uint32_t rng = 0x12345678u;
static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static uint64_t fnv(uint64_t h, const float *x, int n)
{
    int i, k;
    for (i = 0; i < n; i++) {
        uint32_t u;
        memcpy(&u, &x[i], 4);
        for (k = 0; k < 4; k++) {
            h ^= (u >> (8 * k)) & 0xFFu;
            h *= 0x100000001B3ull;
        }
    }
    return h;
}

#define NSC 64
static char names[NSC][40];
static uint64_t hashes[NSC];
static int nsc;
static uint64_t ins0;
static uint64_t instr_now(void)
{
#ifdef __APPLE__
    struct rusage_info_v4 ri;
    if (!proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&ri))
        return ri.ri_instructions;
#endif
    return 0;
}
static double best[NSC];
static void result(const char *name, uint64_t h, int samples)
{
    double ips = (double)(instr_now() - ins0) / (double)samples;
    if (best[nsc] == 0.0 || ips < best[nsc])
        best[nsc] = ips;
    snprintf(names[nsc], sizeof names[nsc], "%s", name);
    hashes[nsc++] = h;
}

/* block sizes: fixed, or random 1..256 when blk is 0 */
static int blksz(int blk) { return blk ? blk : 1 + (int)(rnd() % NB); }

/* ---- bass303 ---- */
static bass303_t b3[2];
/* wave, drive type, lite (0 / 1 / 2 = switching), block, pots swept */
static void s303(const char *name, int wave, int drv, int lite, int blk, int sweep, int seconds)
{
    static float out[2][NB];
    uint64_t h = 0xCBF29CE484222325ull;
    int t = 0, total = 44100 * seconds, v, step = 0, next = 0, held = 0;
    ins0 = instr_now();
    rng = 0x9E3779B9u ^ (uint32_t)(wave * 7 + drv * 31 + lite * 131 + blk * 7919 + sweep);
    for (v = 0; v < 2; v++) {
        bass303_init(&b3[v]);
        bass303_set(&b3[v], BASS303_WAVE, wave);
        bass303_set(&b3[v], BASS303_DRVTYPE, drv);
        bass303_set(&b3[v], BASS303_DRIVE, drv ? 90 : 0);
        bass303_set_lite(&b3[v], lite == 1);
    }
    while (t < total) {
        int n = blksz(blk);
        if (n > total - t)
            n = total - t;
        if (t >= next) {                          /* a 16th at ~125 BPM; every 16 steps a 1.5 s rest */
            int note = 30 + (int)(rnd() % 30), acc = (rnd() % 3) == 0, sl = (rnd() % 4) == 0;
            if ((step & 15) == 15) {
                for (v = 0; v < 2; v++)
                    bass303_note_off(&b3[v]);
                held = 0;
                next = t + 66150;
            } else {
                for (v = 0; v < 2; v++) {
                    if ((rnd() % 5) == 0 && held) {
                        bass303_note_off(&b3[v]);
                    } else
                        bass303_note_on(&b3[v], note + 12 * v, acc, sl && held);
                }
                held = 1;
                next = t + 5292;
            }
            step++;
            if (sweep)
                for (v = 0; v < 2; v++) {
                    int p = (int)(rnd() % BASS303_NPARAMS), max = bass303_param(p)->max;
                    if (p == BASS303_WAVE || p == BASS303_DRVTYPE)
                        continue;
                    bass303_set(&b3[v], p, (int)(rnd() % (unsigned)(max + 1)));
                }
            if (lite == 2 && (step % 5) == 0)
                for (v = 0; v < 2; v++)
                    bass303_set_lite(&b3[v], (step / 5) & 1);
        }
        for (v = 0; v < 2; v++) {
            bass303_render(&b3[v], out[v], n);
            h = fnv(h, out[v], n);
        }
        t += n;
    }
    result(name, h, total);
}

/* every Volume with the drive off: a note on both voices (saw, square) at each, the drive type cycling Off, Soft,
 * RAT at Drive 0 (a bypass, so the same as Off) */
static void s303_vol(const char *name)
{
    static float out[2][NB];
    uint64_t h = 0xCBF29CE484222325ull;
    int vol, v, k;
    ins0 = instr_now();
    for (v = 0; v < 2; v++) {
        bass303_init(&b3[v]);
        bass303_set(&b3[v], BASS303_WAVE, v);
        bass303_set(&b3[v], BASS303_DRIVE, 0);
    }
    for (vol = 0; vol <= 127; vol++) {
        for (v = 0; v < 2; v++) {
            bass303_set(&b3[v], BASS303_VOLUME, vol);
            bass303_set(&b3[v], BASS303_DRVTYPE, vol % 3);
            bass303_note_on(&b3[v], 36 + vol % 24 + 12 * v, vol & 1, 0);
        }
        for (k = 0; k < 8; k++)
            for (v = 0; v < 2; v++) {
                bass303_render(&b3[v], out[v], NB);
                h = fnv(h, out[v], NB);
            }
    }
    result(name, h, 128 * 8 * NB);
}

/* ---- stab: every shape over a TB-3PO-like line (accents, slides, ties as held notes, rests), pots swept,
 * random or fixed block sizes ---- */
static void sstab(const char *name, int shape, int blk, int sweep, int seconds)
{
    static stab_t st;
    static float out[NB];
    uint64_t h = 0xCBF29CE484222325ull;
    int t = 0, total = 44100 * seconds, step = 0, next = 0, held = 0;
    ins0 = instr_now();
    rng = 0x51AB51ABu ^ (uint32_t)(shape * 7919 + blk * 31 + sweep);
    stab_init(&st);
    stab_set(&st, STAB_SHAPE, shape);
    while (t < total) {
        int n = blksz(blk);
        if (n > total - t)
            n = total - t;
        if (t >= next) {
            if ((rnd() % 4) == 0 && held) {
                stab_note_off(&st);
                held = 0;
            } else if ((rnd() % 3) != 0) {          /* else a tie: nothing new */
                int note = 45 + (int)(rnd() % 24), acc = (rnd() % 3) == 0, sl = (rnd() % 4) == 0;
                stab_note_on(&st, note, acc, sl && held);
                held = 1;
            }
            next = t + 5292;
            if (sweep && (++step % 3) == 0) {
                int p = (int)(rnd() % STAB_NPARAMS);
                if (p != STAB_SHAPE)
                    stab_set(&st, p, (int)(rnd() % (unsigned)(stab_param(p)->max + 1)));
            }
        }
        stab_render(&st, out, n);
        h = fnv(h, out, n);
        t += n;
    }
    result(name, h, total);
}

/* ---- pad: a held chord drifting, a noise drone, a riser, and a line with every knob and the tempo swept ---- */
enum { PAD_HELD, PAD_DRONE, PAD_RISER, PAD_SWEPT };
static void spad(const char *name, int what, int blk, int seconds)
{
    static stab_t st;
    static float out[NB];
    uint64_t h = 0xCBF29CE484222325ull;
    int t = 0, total = 44100 * seconds, next = 0, held = 0, step = 0;
    ins0 = instr_now();
    rng = 0x9AD09AD0u ^ (uint32_t)(what * 7919 + blk * 31);
    stab_init_pad(&st);
    stab_set_bpm(&st, 128.0f);
    if (what != PAD_SWEPT) {
        stab_set(&st, PAD_DRIFT, what == PAD_HELD ? 80 : 110);
        stab_set(&st, PAD_NOISE, what == PAD_DRONE ? 127 : what == PAD_RISER ? 50 : 0);
        stab_set(&st, PAD_RISE, what == PAD_RISER ? 2 : 0);            /* 2 bars: 3.75 s */
    }
    while (t < total) {
        int n = blksz(blk);
        if (n > total - t)
            n = total - t;
        if (t >= next) {
            if (what != PAD_SWEPT) {                                    /* one note, released near the end */
                if (!t)
                    stab_note_on(&st, 45, 0, 0);
                else
                    stab_note_off(&st);
                next = t ? total : total - 44100;
            } else {
                if ((rnd() % 4) == 0 && held) {
                    stab_note_off(&st);
                    held = 0;
                } else if ((rnd() % 3) != 0) {
                    int note = 40 + (int)(rnd() % 24), acc = (rnd() % 3) == 0, sl = (rnd() % 4) == 0;
                    stab_note_on(&st, note, acc, sl && held);
                    held = 1;
                }
                next = t + 5292;
                if ((++step % 2) == 0) {
                    int p = (int)(rnd() % PAD_NPARAMS);
                    stab_set(&st, p, (int)(rnd() % (unsigned)(pad_param(p)->max + 1)));
                }
                if ((step % 7) == 0)
                    stab_set_bpm(&st, (float)(60 + rnd() % 200));
            }
        }
        stab_render(&st, out, n);
        h = fnv(h, out, n);
        t += n;
    }
    result(name, h, total);
}

/* ---- sub: a line low down (accents, slides, ties, rests) at one REESE, or every knob swept ---- */
static void ssub(const char *name, int reese, int blk, int sweep, int seconds)
{
    static sub_t sb;
    static float out[NB];
    uint64_t h = 0xCBF29CE484222325ull;
    int t = 0, total = 44100 * seconds, step = 0, next = 0, held = 0;
    ins0 = instr_now();
    rng = 0x5BB05BB0u ^ (uint32_t)(reese * 7919 + blk * 31 + sweep);
    sub_init(&sb);
    sub_set(&sb, SUB_REESE, reese);
    while (t < total) {
        int n = blksz(blk);
        if (n > total - t)
            n = total - t;
        if (t >= next) {
            if ((rnd() % 4) == 0 && held) {
                sub_note_off(&sb);
                held = 0;
            } else if ((rnd() % 3) != 0) {          /* else a tie: nothing new */
                int note = 24 + (int)(rnd() % 24), acc = (rnd() % 3) == 0, sl = (rnd() % 3) == 0;
                sub_note_on(&sb, note, acc, sl && held);
                held = 1;
            }
            next = t + 5292;
            if (sweep && (++step % 2) == 0) {
                int p = (int)(rnd() % SUB_NPARAMS);
                sub_set(&sb, p, (int)(rnd() % (unsigned)(sub_param(p)->max + 1)));
            }
        }
        sub_render(&sb, out, n);
        h = fnv(h, out, n);
        t += n;
    }
    result(name, h, total);
}

/* the FM engine from one of its starts: notes, accents, slides, ties and idle gaps (or, HELD, four pairs held with
 * feedback: the budget's bench) */
static void sfm(const char *name, int start, int blk, int sweep, int held4, int seconds)
{
    static fm_t fv;
    static float out[NB];
    uint64_t h = 0xCBF29CE484222325ull;
    int t = 0, total = 44100 * seconds, step = 0, next = 0, held = 0;
    ins0 = instr_now();
    rng = 0xF0F0A5A5u ^ (uint32_t)(start * 7919 + blk * 31 + sweep);
    fm_init(&fv);
    fm_start(&fv, start);
    if (held4) {
        fm_set(&fv, FM_SHAPE, STAB_M7);
        fm_set(&fv, FM_SUSTAIN, 127);
        fm_set(&fv, FM_FDBK, 100);
        fm_note_on(&fv, 57, 0, 0);
    }
    while (t < total) {
        int n = blksz(blk);
        if (n > total - t)
            n = total - t;
        if (!held4 && t >= next) {
            if ((rnd() % 4) == 0 && held) {
                fm_note_off(&fv);
                held = 0;
            } else if ((rnd() % 3) != 0) {          /* else a tie: nothing new */
                int note = 36 + (int)(rnd() % 36), acc = (rnd() % 3) == 0, sl = (rnd() % 3) == 0;
                fm_note_on(&fv, note, acc, sl && held);
                held = 1;
            }
            next = t + 5292;
            if (sweep && (++step % 2) == 0) {
                int p = (int)(rnd() % FM_NPARAMS);
                fm_set(&fv, p, (int)(rnd() % (unsigned)(fm_param(p)->max + 1)));
            }
        }
        fm_render(&fv, out, n);
        h = fnv(h, out, n);
        t += n;
    }
    result(name, h, total);
}

static void scenarios(void)
{
    nsc = 0;
    s303("303_saw", 0, BASS303_DRV_OFF, 0, 0, 0, 8);
    s303("303_sqr", 1, BASS303_DRV_OFF, 0, 0, 0, 8);
    s303("303_saw_sweep", 0, BASS303_DRV_OFF, 0, 0, 1, 8);
    s303("303_sqr_sweep", 1, BASS303_DRV_OFF, 0, 0, 1, 8);
    s303("303_soft_saw", 0, BASS303_DRV_SOFT, 0, 0, 1, 6);
    s303("303_soft_sqr", 1, BASS303_DRV_SOFT, 0, 0, 1, 6);
    s303("303_rat_saw", 0, BASS303_DRV_RAT, 0, 0, 1, 6);
    s303("303_rat_sqr", 1, BASS303_DRV_RAT, 0, 0, 1, 6);
    s303("303_blk1", 0, BASS303_DRV_SOFT, 0, 1, 1, 3);
    s303("303_blk37", 1, BASS303_DRV_RAT, 0, 37, 1, 6);
    s303("303_blk256", 0, BASS303_DRV_OFF, 0, 256, 1, 6);
    s303("303_lite", 0, BASS303_DRV_OFF, 1, 0, 1, 6);
    s303("303_lite_sqr_rat", 1, BASS303_DRV_RAT, 1, 0, 1, 6);
    s303("303_lite_switch", 0, BASS303_DRV_SOFT, 2, 0, 1, 8);
    s303_vol("303_volume");
    sstab("stab_min", STAB_MIN, 0, 0, 6);
    sstab("stab_m7_sweep", STAB_M7, 0, 1, 8);
    sstab("stab_5th_blk256", STAB_FIFTH, 256, 1, 6);
    sstab("stab_sus4_blk1", STAB_SUS4, 1, 0, 2);
    sstab("stab_phryg_sweep", STAB_PHRYG, 37, 1, 6);
    spad("pad_held_drift", PAD_HELD, 0, 8);
    spad("pad_noise_drone", PAD_DRONE, 256, 8);
    spad("pad_riser", PAD_RISER, 37, 6);
    spad("pad_swept", PAD_SWEPT, 0, 8);
    ssub("sub_sine", 0, 0, 0, 6);
    ssub("sub_reese_sweep", 127, 37, 1, 8);
    ssub("sub_mid_blk1", 64, 1, 0, 2);
    ssub("sub_swept_blk256", 64, 256, 1, 8);
    sfm("fm_bell", FM_BELL, 0, 0, 0, 8);
    sfm("fm_clang_blk37", FM_CLANG, 37, 0, 0, 6);
    sfm("fm_pad_held", FM_PAD, 0, 0, 0, 8);
    sfm("fm_screech_sweep", FM_SCREECH, 0, 1, 0, 8);
    sfm("fm_blk1", FM_BELL, 1, 1, 0, 2);
    sfm("fm_held4", FM_BELL, 64, 0, 1, 8);
}

int main(int argc, char **argv)
{
    FILE *f;
    int i, fails = 0, write = argc > 2 && !strcmp(argv[2], "--write");
    if (argc < 2) {
        fprintf(stderr, "usage: %s GOLDEN [--write]\n", argv[0]);
        return 2;
    }
    scenarios();
    if (getenv("DSP_HASH_BENCH")) {
        for (i = 1; i < 5; i++)
            scenarios();
        for (i = 0; i < nsc; i++)
            printf("  bench %-18s %8.1f host instructions / sample\n", names[i], best[i]);
    }
    if (write) {
        f = fopen(argv[1], "w");
        if (!f)
            return 2;
        for (i = 0; i < nsc; i++)
            fprintf(f, "%s %016llx\n", names[i], (unsigned long long)hashes[i]);
        fclose(f);
        printf("wrote %d hashes to %s\n", nsc, argv[1]);
        return 0;
    }
    f = fopen(argv[1], "r");
    if (!f) {
        printf("no golden file %s\n", argv[1]);
        return 1;
    }
    for (i = 0; i < nsc; i++) {
        char nm[64];
        unsigned long long g;
        if (fscanf(f, "%63s %llx", nm, &g) != 2 || strcmp(nm, names[i])) {
            printf("  FAIL golden file out of step at %s\n", names[i]);
            fails++;
            break;
        }
        printf("  %s %-18s %016llx%s\n", g == hashes[i] ? "ok  " : "FAIL", names[i], (unsigned long long)hashes[i],
               g == hashes[i] ? "" : " (golden differs)");
        fails += g != hashes[i];
    }
    fclose(f);
    printf(fails ? "dsp_hash: FAIL\n" : "dsp_hash: every engine bit for bit as the golden renders\n");
    return fails != 0;
}
