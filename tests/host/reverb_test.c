/* SPDX-License-Identifier: GPL-3.0-only */
/* The reverb, ROOM (fxbus.c).
 *
 * Most of this compares ROOM's output with a float reference written out here: the same network (the
 * high-pass, the diffusers, eight lines with their dampers, the mix and the output filter), with plain
 * float lines and diffusers and fxbus's own coefficients. The two differ only by ROOM's storage (8-bit
 * block-float lines, int16 diffusers, and the emphasis around the lines, which moves their rounding
 * noise down in frequency and raises its total), which puts their outputs 32 to 37 dB apart; the check
 * allows 30 (REF_DB). Anything else that differs in ROOM's signal path fails it: a read or write in the
 * wrong place, a wrong sign, a wrong damper or filter, even a diffuser's gain 2 % off. A wrong
 * coefficient passes, since both sides use the same ones (the loop gains, the dampers, the knob
 * mapping); a separate check holds ROOM's decay times to those measured when they were set.
 *
 * Checked:
 *  - a block of a line comes back from storage (fx_rm_commit, fx_rm_unpack) within half a step, at
 *    the finest step that holds it, and a block under FX_RM_TINY as silence;
 *  - the output against the reference's, at each reverb knob's ends and middle, in calls of
 *    irregular sizes, as the engine's are (split at sequencer events);
 *  - the tail sounds until the reference's is under -105 dB (no gate above ROOM's own, FX_RM_TINY),
 *    then reaches exact silence, and ROOM goes idle;
 *  - ROOM's decay times at settings across the knobs, in three bands, are as measured when the knob
 *    mapping was last changed (within 10 %);
 *  - L and R are uncorrelated and as loud;
 *  - RvLvl 0 is silent;
 *  - a full-scale send at the longest decay stays finite;
 *  - turning RvDec or RvTone while ROOM plays sets the coefficients of a fresh ROOM;
 *  - mono is the stereo left;
 *  - FREEZE: held for minutes the tail neither grows, dies away nor gains DC; on and off without a
 *    click; let go it fades in about 1 s; the send and the knobs wait while held.
 * Last, it prints the host time per sample (information only).
 *
 * The sends and the test blocks are pseudo-random from a fixed seed for each check, so every run is
 * the same. fxbus.c is included, not linked, for the block format's static functions. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../firmware/src/dsp/fxbus.c"

#define N 256
#define FS 44100
static int fails;
static void check(int ok, const char *what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}
static unsigned rs = 12345u;
static float rnd(void) { rs = rs * 1664525u + 1013904223u; return (float)(int)(rs >> 9) / 4194304.0f - 1.0f; }

static fxbus_t F, G;
static int16_t dl1[88200], dl2[88200];
static const float zero[N];

/* ---- the lines' block format (fx_rm_commit, fx_rm_unpack) ---- */
static fx_room_t rvb;                                       /* line 0's ring starts at block 0 */

/* Store v[0 .. 16) as a block of line 0, decode it into out (at gain 1) and check it. A block whose peak
 * is under FX_RM_TINY must come back as zeros. Any other must come back within half a step of v, at
 * the finest step that holds its peak: 63.75 to 127.5 steps (a peak of 127.5 rounds to 128, past the
 * mantissa's range). Return whether the block passed. */
static int block_ok(const float *v, float *out)
{
    fx_room_t *rm = &rvb;
    float peak = 0;
    int ok;
    for (int k = 0; k < FX_RM_BLK; k++) {
        rm->stage[0][k] = v[k];
        peak = fmaxf(peak, fabsf(v[k]));
    }
    const int stored = fx_rm_commit(rm, 0);
    fx_rm_unpack(rm, 0, 0, FX_RM_BLK, 1.0f, out);
    if (peak < FX_RM_TINY) {
        ok = !stored;
        for (int k = 0; k < FX_RM_BLK; k++)
            ok &= out[k] == 0.0f;
        return ok;
    }
    const double step = ldexp(1.0, rm->exp[0] - 7);
    ok = stored && peak >= 63.75 * step && peak < 127.5 * step;
    for (int k = 0; k < FX_RM_BLK; k++)
        ok &= fabs((double)out[k] - v[k]) <= 0.5 * step;
    return ok;
}

/* Check the lines' block format: blocks stored and decoded come back as block_ok requires, and the
 * decodes of part of a block that fx_rm_fetch makes, at a gain, give exactly those samples of the
 * whole times the gain.
 *
 *  - 20000 blocks of uniform noise, at peaks from about 2^-20 to 8 (the block's scale is a random
 *    power of two), which puts peaks all through each step's range;
 *  - one sample at each edge of the format, the block's other samples smaller: the peak at 127.5 steps
 *    and just under it, at a power of two, negative at both, 15.9, at FX_RM_TINY;
 *  - whole blocks just under FX_RM_TINY, of zeros, and of -0;
 *  - fx_rm_fetch's two ranges of one block, [FX_RM_OFF, 16) and [0, FX_RM_OFF), at gain 0.37 (their
 *    ends must be constants: fx_rm_unpack's loop is unrolled completely). */
static void test_block_format(void)
{
    const float EDGE[] = {127.5f / 128, nextafterf(127.5f / 128, 0.0f), 1.0f, -127.5f / 128, -1.0f, 15.9f,
                          FX_RM_TINY};
    const float WHOLE[] = {nextafterf(FX_RM_TINY, 0.0f), 0.0f, -0.0f};
    const fx_room_t *rm = &rvb;
    const int32_t off = FX_RM_OFF(FX_RM_L0);
    float v[FX_RM_BLK], out[FX_RM_BLK], part[FX_RM_BLK];
    int bad = 0, same = 1;
    char what[160];

    /* The noise blocks. */
    rs = 21u;
    for (int b = 0; b < 20000; b++) {
        const float scale = ldexpf(1.0f, -19 + (int)((rnd() + 1.0f) * 11.5f));
        for (int k = 0; k < FX_RM_BLK; k++)
            v[k] = scale * rnd();
        bad += !block_ok(v, out);
    }
    snprintf(what, sizeof what, "the lines' blocks: 20000 noise blocks within half a step, at the finest (%d bad)", bad);
    check(bad == 0, what);

    /* The edges, then the silent blocks. */
    bad = 0;
    rs = 22u;
    for (unsigned c = 0; c < sizeof EDGE / sizeof EDGE[0]; c++) {
        for (int k = 0; k < FX_RM_BLK; k++)
            v[k] = 0.5f * EDGE[c] * rnd();
        v[5] = EDGE[c];
        bad += !block_ok(v, out);
    }
    for (unsigned c = 0; c < sizeof WHOLE / sizeof WHOLE[0]; c++) {
        for (int k = 0; k < FX_RM_BLK; k++)
            v[k] = WHOLE[c];
        bad += !block_ok(v, out);
    }
    snprintf(what, sizeof what, "the lines' blocks: the format's edges and silence (%d bad)", bad);
    check(bad == 0, what);

    /* The partial decodes. */
    for (int k = 0; k < FX_RM_BLK; k++)
        v[k] = 0.3f * rnd();
    block_ok(v, out);
    fx_rm_unpack(rm, 0, off, FX_RM_BLK, 0.37f, part);
    fx_rm_unpack(rm, 0, 0, off, 0.37f, part + FX_RM_BLK - off);
    for (int k = 0; k < FX_RM_BLK; k++)
        same &= part[(k - off + FX_RM_BLK) % FX_RM_BLK] == (float)(rm->man[k] * ldexp((double)0.37f, rm->exp[0] - 7));
    check(same, "the lines' blocks: fx_rm_fetch's two part decodes, at a gain, are those samples times the gain");
}

/* ---- the reference: fxbus.c's ROOM with float lines and diffusers ---- */
static const int RL[8] = {FX_RM_L0, FX_RM_L1, FX_RM_L2, FX_RM_L3, FX_RM_L4, FX_RM_L5, FX_RM_L6, FX_RM_L7};
static const float RIN[8] = {1, 1, -1, 1, 1, -1, -1, 1};
static const int DL[4] = {FX_RM_D0, FX_RM_D1, FX_RM_D2, FX_RM_D3};
static const float DG[4] = {FX_RM_G0, FX_RM_G1, FX_RM_G2, FX_RM_G3};
typedef struct {
    float line[8][FX_RM_LMAX], dif[4][FX_RM_DIF_TOTAL], lp[8], tl, tr;
    int pos[8], dpos[4];
    dsp_biquad_t hp;
} ref_t;
static ref_t R;

/* Run the reference over in[0 .. n) into ol and orr, with the coefficients and output gain of f. */
static void ref_run(ref_t *r, const fxbus_t *f, const float *in, float *ol, float *orr, int n)
{
    const fx_room_t *rm = &f->room;
    const float lvl = f->rv_level * rm->out_gain * 0.35355339f * rm->tap_k;
    for (int i = 0; i < n; i++) {
        float x = dsp_biquad_tick(&r->hp, in[i]), s[8];
        for (int k = 0; k < 4; k++) {
            float bo = r->dif[k][r->dpos[k]], v = x + DG[k] * bo;
            r->dif[k][r->dpos[k]] = v;
            x = bo - DG[k] * v;
            r->dpos[k] = (r->dpos[k] + 1) % DL[k];
        }
        for (int j = 0; j < 8; j++) {
            float v = r->line[j][r->pos[j]];
            r->lp[j] = rm->a[j] * r->lp[j] + rm->c[j] * v;   /* (c has the loop gain and the mix's 1/sqrt(8)) */
            s[j] = r->lp[j];
        }
        for (int h = 1; h < 8; h <<= 1)
            for (int j = 0; j < 8; j += h << 1)
                for (int k = j; k < j + h; k++) {
                    float u = s[k], w = s[k + h];
                    s[k] = u + w;
                    s[k + h] = u - w;
                }
        /* the outputs: the mix's rows 1 (L: + - + - + - + -) and 6 (R: + + - - - - + +), before the input,
         * the lines' mean damper undone (fxbus's tap_a, tap_k) */
        ol[i] = (s[1] - rm->tap_a * r->tl) * lvl;
        orr[i] = (s[6] - rm->tap_a * r->tr) * lvl;
        r->tl = s[1];
        r->tr = s[6];
        for (int j = 0; j < 8; j++) {
            r->line[j][r->pos[j]] = s[j] + x * 0.35355339f * RIN[j];
            r->pos[j] = (r->pos[j] + 1) % RL[j];
        }
    }
}

/* Set f up fresh, with only the reverb heard (no distortion or glue, full volume): the given RvDec and
 * RvTone, and every other knob at its default. */
static void setup(fxbus_t *f, int16_t *dl, int dec, int tone)
{
    fxbus_init(f, dl, 88200);
    fxbus_set(f, FX_DIST, 0);
    fxbus_set(f, FX_COMP, 0);
    fxbus_set(f, FX_VOLUME, 127);
    fxbus_set(f, FX_RV_DECAY, dec);
    fxbus_set(f, FX_RV_TONE, tone);
}

/* Fill x with samples [t0, t0 + n) of the send: noise bursts (snare-like, 50 ms at RMS about 0.5)
 * every half second before sample `on`, then silence. */
static void send(float *x, int t0, int n, int on)
{
    for (int i = 0; i < n; i++) {
        int t = t0 + i;
        x[i] = (t < on && t % (FS / 2) < FS / 20) ? 0.85f * rnd() : 0.0f;
    }
}

/* call sizes: every phase against the lines' 16-sample blocks, and whole blocks */
static const int SZ[] = {256, 13, 256, 1, 37, 256, 200, 3, 256, 64};
#define NSZ ((int)(sizeof SZ / sizeof SZ[0]))

/* The level the reference's tail must fall under before ROOM's may go silent: ROOM's blocks go silent
 * under FX_RM_TINY (-120 dB at their peak), about 110 dB under the reference here. A gate ten times
 * higher fails at most settings, and one a hundred times higher at all of them. */
#define TAIL_DB -105.0
/* The most the output may differ from the reference's, in dB of it: ROOM's storage puts them 32 to 37
 * dB apart, the most at the longest settings. */
#define REF_DB -30.0

/* Check ROOM against the float reference at each reverb knob's ends and middle, and that its tail goes
 * silent and idle, but no sooner than the reference's falls under TAIL_DB, with its sides
 * uncorrelated and as loud.
 *
 * At each setting, send 3 s of bursts and then 11 s of silence through ROOM and the reference, in
 * calls of every size in SZ. The difference must be under REF_DB of the reference. The output must
 * sound until the reference is under TAIL_DB, reach exact silence before the end, and ROOM go idle.
 * L and R must be uncorrelated (|r| < 0.5) and within 3 dB of each other. */
static void test_against_reference(void)
{
    /* Decay, Tone, LowCut, Level (-1: the default) */
    static const int SET[][4] = {{127, 15, -1, -1}, {127, 115, -1, -1}, {73, 57, -1, -1}, {0, 0, -1, -1},
                                 {64, 64, 0, -1}, {64, 64, 64, -1}, {64, 64, 127, -1}, {64, 64, -1, 64},
                                 {64, 64, -1, 127}};
    float x[N], l[N], r[N], rl[N], rr[N];
    for (unsigned c = 0; c < sizeof SET / sizeof SET[0]; c++) {
        double e = 0, d = 0, el = 0, er = 0, elr = 0, ew = 0;
        int last = -1, idle_at = -1, ref_until = -1;
        const int on = 520 * N;                              /* 3 s of bursts, then the tail: 14 s in all */
        char what[160];

        setup(&F, dl1, SET[c][0], SET[c][1]);
        if (SET[c][2] >= 0)
            fxbus_set(&F, FX_RV_HPF, SET[c][2]);
        if (SET[c][3] >= 0)
            fxbus_set(&F, FX_RV_LEVEL, SET[c][3]);
        memset(&R, 0, sizeof R);
        R.hp = F.rv_hp;                                      /* the same high-pass, fresh */
        rs = 777u;

        /* Play the bursts and the tail through both, measuring as they go: the difference, each side's
         * energy and their product, the last sample that wasn't silent, when ROOM went idle, and the
         * end of the reference's last 1024-sample window over TAIL_DB (its mean square, L plus R). */
        for (int t0 = 0, k = c; t0 < 2400 * N; k++) {
            const int n = SZ[k % NSZ];
            send(x, t0, n, on);
            fxbus_process_st(&F, zero, zero, x, zero, l, r, n);
            ref_run(&R, &F, x, rl, rr, n);
            for (int i = 0; i < n; i++) {
                float vl = rl[i] * F.volume, vr = rr[i] * F.volume;
                e += (double)vl * vl + (double)vr * vr;
                d += (double)(l[i] - vl) * (l[i] - vl) + (double)(r[i] - vr) * (r[i] - vr);
                el += (double)l[i] * l[i];
                er += (double)r[i] * r[i];
                elr += (double)l[i] * r[i];
                if (l[i] != 0.0f || r[i] != 0.0f)
                    last = t0 + i;
                ew += (double)vl * vl + (double)vr * vr;
                if ((t0 + i + 1) % 1024 == 0) {
                    if (ew > 1024 * pow(10.0, TAIL_DB / 10))
                        ref_until = t0 + i + 1;
                    ew = 0;
                }
            }
            t0 += n;
            if (idle_at < 0 && t0 >= on && F.room.quiet >= FX_RM_QUIET)
                idle_at = t0;
        }

        /* Check the difference, the silence and idle, and the two sides. */
        snprintf(what, sizeof what,
                 "Decay %3d Tone %3d LowCut %3d Level %3d: against the float reference %.1f dB (< %.0f)",
                 SET[c][0], SET[c][1], fxbus_get(&F, FX_RV_HPF), fxbus_get(&F, FX_RV_LEVEL), 10 * log10(d / e),
                 REF_DB);
        check(10 * log10(d / e) < REF_DB, what);
        snprintf(what, sizeof what,
                 "  sounds until %.2f s after the last burst (the reference over %.0f dB until %.2f s), then silent, "
                 "idle at %.2f s",
                 (last - on) / (double)FS, TAIL_DB, (ref_until - on) / (double)FS, (idle_at - on) / (double)FS);
        check(last >= ref_until && last < 2300 * N && idle_at > 0, what);
        snprintf(what, sizeof what, "  L and R: correlation %.2f (|r| < 0.5), R/L %+.1f dB (within 3)",
                 elr / sqrt(el * er), 10 * log10(er / el));
        check(fabs(elr / sqrt(el * er)) < 0.5 && fabs(10 * log10(er / el)) < 3.0, what);
    }
}

/* A biquad band-pass (RBJ, 0 dB at its centre), in double: the decay check's own filter. */
typedef struct { double b0, b2, a1, a2, x1, x2, y1, y2; } bp_t;
static void bp_set(bp_t *f, double fc, double q)
{
    const double w = 2 * M_PI * fc / FS, al = sin(w) / (2 * q), a0 = 1 + al;
    memset(f, 0, sizeof *f);
    f->b0 = al / a0;
    f->b2 = -al / a0;
    f->a1 = -2 * cos(w) / a0;
    f->a2 = (1 - al) / a0;
}
static double bp_tick(bp_t *f, double x)
{
    const double y = f->b0 * x + f->b2 * f->x2 - f->a1 * f->y1 - f->a2 * f->y2;
    f->x2 = f->x1; f->x1 = x;
    f->y2 = f->y1; f->y1 = y;
    return y;
}

#define DLEN (3 * FS)                                       /* the decay check's render: 3 s */
#define DBURST (FS / 50)                                    /* its burst: 20 ms */

/* Return a decay time, in seconds, of h[0 .. n) in the band around fc: band-pass it (two passes), then
 * take the time from -3 to -23 dB of its backward-integrated energy, times 3 (as the knob
 * mapping was fitted). */
static double band_t60(const float *h, int n, double fc)
{
    static double e[DLEN];
    bp_t f1, f2;
    double acc = 0;
    int t3 = -1, t23 = -1;
    bp_set(&f1, fc, 1.4);
    bp_set(&f2, fc, 1.4);
    for (int i = 0; i < n; i++)
        e[i] = bp_tick(&f2, bp_tick(&f1, h[i]));
    for (int i = n - 1; i >= 0; i--) {
        acc += e[i] * e[i];
        e[i] = acc;
    }
    for (int i = 0; i < n && t23 < 0; i++) {
        const double db = 10 * log10(e[i] / e[0] + 1e-30);
        if (t3 < 0 && db < -3)
            t3 = i;
        if (db < -23)
            t23 = i;
    }
    return t23 > 0 ? 3.0 * (t23 - t3) / FS : -1.0;
}

/* Fill l and r with the reverb's response, wet only, to a 20 ms white-noise burst at RMS 0.6 (a
 * snare's send level), from a fixed seed: the decay check's material. */
static void burst_response(int dec, int tone, float *l, float *r)
{
    uint32_t rng = 12345u;
    setup(&F, dl1, dec, tone);
    for (int b = 0; b < DLEN; b += N) {
        const int n = DLEN - b < N ? DLEN - b : N;
        float in[N];
        for (int i = 0; i < n; i++) {
            rng = rng * 1664525u + 1013904223u;
            in[i] = b + i < DBURST ? 0.6f * 1.7320508f * ((float)(rng >> 8) / 8388608.0f - 1.0f) : 0.0f;
        }
        fxbus_process_st(&F, zero, zero, in, zero, l + b, r + b, n);
    }
}

/* Check ROOM's decay times against those it had when its knob mapping (fx_room_coeffs) was last set,
 * so that a broken mapping or broken coefficients (fx_room_times) fail, which the comparison with the
 * reference can't see.
 *
 * At six settings across the knobs, measure the decay time in three bands (350, 1400 and 4500 Hz) on
 * the same burst, L and R averaged. Each must be within 10 % of its value in DECAY_T. */
static void test_decay_times(void)
{
    static const int SET[][2] = {{0, 0}, {20, 60}, {73, 57}, {100, 30}, {127, 15}, {127, 115}};
    static const double FC[] = {350.0, 1400.0, 4500.0};
    /* the times (s) at each setting in SET, in each band in FC, measured when ROOM became X0X's only
     * reverb (2026-10-31) */
    static const double DECAY_T[][3] = {{0.181, 0.200, 0.210}, {0.191, 0.212, 0.220}, {0.383, 0.370, 0.282},
                                        {0.763, 0.542, 0.303}, {1.876, 0.967, 0.324}, {2.169, 1.995, 1.224}};
    static float l[DLEN], r[DLEN];
    double worst = 0;
    char what[160];
    for (unsigned c = 0; c < sizeof SET / sizeof SET[0]; c++) {
        double t[3];
        burst_response(SET[c][0], SET[c][1], l, r);
        for (unsigned k = 0; k < 3; k++) {
            t[k] = (band_t60(l + DBURST, DLEN - DBURST, FC[k]) + band_t60(r + DBURST, DLEN - DBURST, FC[k])) / 2;
            worst = fmax(worst, fabs(t[k] / DECAY_T[c][k] - 1));
        }
        printf("       Decay %3d Tone %3d: decay %.3f, %.3f, %.3f s (350, 1400, 4500 Hz)\n", SET[c][0], SET[c][1],
               t[0], t[1], t[2]);
    }
    snprintf(what, sizeof what, "decay times as when the knobs were set: every band within 10 %% (worst %.1f %%)",
             100 * worst);
    check(worst <= 0.10, what);
}

/* Check that with RvLvl at 0, ROOM puts out nothing at all, exactly. */
static void test_level_zero(void)
{
    float x[N], l[N], r[N];
    int silent = 1;
    setup(&F, dl1, 100, 70);
    fxbus_set(&F, FX_RV_LEVEL, 0);
    rs = 4u;
    for (int b = 0; b < 400; b++) {
        send(x, b * N, N, 300 * N);
        fxbus_process_st(&F, zero, zero, x, zero, l, r, N);
        for (int i = 0; i < N; i++)
            silent &= l[i] == 0.0f && r[i] == 0.0f;
    }
    check(silent, "RvLvl 0: silent");
}

/* Return how many of ROOM's diffuser cells hold the clamp's value (+-32767). */
static int diffusers_clamped(const fxbus_t *f)
{
    const fx_room_t *rm = &f->room;
    int k = 0;
    for (int i = 0; i < FX_RM_DIF_TOTAL; i++)
        k += rm->dif[i] == 32767 || rm->dif[i] == -32767;
    return k;
}

/* Check that the hottest sends stay within the diffusers' range and the output finite, at the longest
 * decay with no low cut.
 *
 *  - A full-scale sine sweeping from 60 Hz to 1 kHz at x1.61 (a part's level at 127): the output
 *    stays finite and under 100.
 *  - Noise bursts (20 ms every 125 ms, peaking at 3) that drive the diffusers about as hard as the
 *    loudest send X0X makes does: to about 8.5 of their 16, where every part at level 127 with its
 *    send up and every voice of both kits on the same steps reach 8.4. No diffuser cell reaches the
 *    clamp.
 *  - The same bursts four times as loud, past anything X0X makes: the clamp holds the cells (some reach
 *    it) and the output stays finite and under 100. */
static void test_hot_send(void)
{
    float x[N], l[N], r[N];
    double ph = 0, peak = 0;
    int finite = 1, clamped = 0;
    char what[120];

    /* The sine sweep. */
    setup(&F, dl1, 127, 115);
    fxbus_set(&F, FX_RV_HPF, 0);
    for (int b = 0; b < 1200; b++) {
        for (int i = 0; i < N; i++) {
            double fr = 60.0 * pow(1000.0 / 60.0, (b * N + i) / (1200.0 * N));
            ph += 2 * M_PI * fr / FS;
            x[i] = (float)(1.61 * sin(ph));
        }
        fxbus_process_st(&F, zero, zero, x, zero, l, r, N);
        for (int i = 0; i < N; i++) {
            finite &= isfinite(l[i]) && isfinite(r[i]);
            peak = fmax(peak, fmax(fabs(l[i]), fabs(r[i])));
        }
    }
    snprintf(what, sizeof what, "a full-scale sweep at the hottest send stays finite (output peak %.2f)", peak);
    check(finite && peak < 100.0, what);

    /* The bursts, at the loudest send and then past it. */
    for (int k = 0; k < 2; k++) {
        const float amp = k ? 12.0f : 3.0f;
        setup(&F, dl1, 127, 115);
        fxbus_set(&F, FX_RV_HPF, 0);
        rs = 11u;
        finite = 1;
        clamped = 0;
        peak = 0;
        for (int b = 0; b < 400; b++) {
            for (int i = 0; i < N; i++)
                x[i] = (b * N + i) % (FS / 8) < FS / 50 ? amp * rnd() : 0.0f;
            fxbus_process_st(&F, zero, zero, x, zero, l, r, N);
            clamped += diffusers_clamped(&F);
            for (int i = 0; i < N; i++) {
                finite &= isfinite(l[i]) && isfinite(r[i]);
                peak = fmax(peak, fmax(fabs(l[i]), fabs(r[i])));
            }
        }
        if (k == 0) {
            snprintf(what, sizeof what, "bursts as hot as the loudest send: no diffuser clamped (%d)", clamped);
            check(clamped == 0 && finite, what);
        } else {
            snprintf(what, sizeof what, "bursts four times louder: the diffusers clamp (%d), output finite (peak %.1f)",
                     clamped, peak);
            check(clamped > 0 && finite && peak < 100.0, what);
        }
    }
}

/* Check that turning RvDec, then RvTone, while ROOM plays gives the coefficients of a fresh ROOM at the
 * new setting.
 *
 * One knob at a time, so that each must recompute the coefficients itself. */
static void test_knobs_while_playing(void)
{
    static const int TURN[2][2] = {{30, 70}, {30, 110}};    /* RvDec and RvTone after each turn */
    float x[N], l[N], r[N];
    setup(&F, dl1, 100, 70);
    rs = 6u;
    for (int b = 0; b < 50; b++) {
        send(x, b * N, N, 50 * N);
        fxbus_process_st(&F, zero, zero, x, zero, l, r, N);
    }
    for (int k = 0; k < 2; k++) {
        fxbus_set(&F, k ? FX_RV_TONE : FX_RV_DECAY, TURN[k][k]);
        setup(&G, dl2, TURN[k][0], TURN[k][1]);
        const fx_room_t *a = &F.room, *g = &G.room;
        check(!memcmp(a->a, g->a, sizeof a->a) && !memcmp(a->c, g->c, sizeof a->c) && a->tap_a == g->tap_a &&
                  a->tap_k == g->tap_k && a->out_gain == g->out_gain,
              k ? "RvTone turned while ROOM plays: its coefficients follow"
                : "RvDec turned while ROOM plays: its coefficients follow");
    }
}

/* Check that ROOM in mono (fxbus_process) is the stereo left, bit for bit. */
static void test_mono(void)
{
    float x[N], l[N], r[N], m[N];
    int same = 1;
    setup(&F, dl1, 100, 70);
    setup(&G, dl2, 100, 70);
    rs = 5u;
    for (int b = 0; b < 400; b++) {
        send(x, b * N, N, 300 * N);
        fxbus_process_st(&F, zero, zero, x, zero, l, r, N);
        fxbus_process(&G, zero, x, zero, m, N);
        same &= !memcmp(l, m, sizeof l);
    }
    check(same, "mono: the stereo left, bit for bit");
}

/* ---- FREEZE (fxbus_freeze) ---- */

/* Run f over samples [t0, t0 + n) of the send in x (0: silence), a block at a time, the outputs into l
 * and r (0: dropped). */
static void run(fxbus_t *f, const float *x, int n, float *l, float *r)
{
    float ol[N], orr[N];
    for (int t = 0; t < n; t += N) {
        const int m = n - t < N ? n - t : N;
        fxbus_process_st(f, zero, zero, x ? x + t : zero, zero, ol, orr, m);
        if (l)
            memcpy(l + t, ol, m * sizeof *l);
        if (r)
            memcpy(r + t, orr, m * sizeof *r);
    }
}

/* Set f up and play it 2 s of noise at a send's level (RMS about 0.3), so that ROOM is full. */
static void fill_room(fxbus_t *f, int16_t *dl, int dec, int tone)
{
    float x[N];
    setup(f, dl, dec, tone);
    for (int t = 0; t < 2 * FS; t += N) {
        for (int i = 0; i < N; i++)
            x[i] = 0.52f * rnd();
        run(f, x, N, 0, 0);
    }
}

static double rms_db(const float *x, int n)
{
    double e = 0;
    for (int i = 0; i < n; i++)
        e += (double)x[i] * x[i];
    return 10 * log10(e / n + 1e-30);
}

#define HOLD_MIN 5
#define HWIN (10 * FS)                                      /* the long hold's windows: 10 s */

/* Hold FREEZE for HOLD_MIN minutes. In each 10 s window, each side's level must stay within 0.5 dB of the
 * first window's (the tail neither grows nor dies away), and its mean (DC) no more than 3 dB over the first
 * window's, 45 dB or more under the level: what the tail held when it froze stays, nothing builds up. Print the level in bands in the first and the last minute: how much the lines' rounding
 * noise has moved the tail's colour (information). */
static void test_freeze_hold(int dec, int tone)
{
    static float l[HWIN], r[HWIN];
    static const double FC[] = {60, 125, 250, 500, 1000, 2000, 4000, 8000, 12000};
    enum { NFC = sizeof FC / sizeof FC[0] };
    double first[2] = {0, 0}, drift = 0, dc = -300, dc0[2] = {0, 0}, grow = -300, band[2][NFC] = {{0}};
    bp_t bp[NFC];
    char what[200];
    rs = 11u;
    fill_room(&F, dl1, dec, tone);
    fxbus_freeze(&F, 1);
    run(&F, 0, FS / 2, 0, 0);
    for (int k = 0; k < NFC; k++)
        bp_set(&bp[k], FC[k], 4.3);
    for (int w = 0; w < HOLD_MIN * 6; w++) {
        run(&F, 0, HWIN, l, r);
        for (int ch = 0; ch < 2; ch++) {
            const float *x = ch ? r : l;
            const double db = rms_db(x, HWIN);
            double mean = 0;
            for (int i = 0; i < HWIN; i++)
                mean += x[i];
            mean /= HWIN;
            const double m = 20 * log10(fabs(mean) + 1e-30) - db;
            dc = fmax(dc, m);
            if (!w) {
                first[ch] = db;
                dc0[ch] = m;
            }
            grow = fmax(grow, m - dc0[ch]);
            drift = fabs(db - first[ch]) > fabs(drift) ? db - first[ch] : drift;
        }
        if (w == 0 || w == HOLD_MIN * 6 - 1)
            for (int k = 0; k < NFC; k++) {
                for (int i = 0; i < HWIN; i++) {
                    const double y = bp_tick(&bp[k], l[i]);
                    band[w != 0][k] += y * y / HWIN;
                }
            }
    }
    snprintf(what, sizeof what, "FREEZE held %d min (Decay %d): level %.1f dB, drifts at most %+.2f dB (within 0.5)",
             HOLD_MIN, dec, first[0], drift);
    check(fabs(drift) <= 0.5, what);
    snprintf(what, sizeof what, "  no DC builds up: at most %+.1f dB over the first window's (under 3), %.0f dB under the level",
             grow, -dc);
    check(grow <= 3.0 && dc <= -45.0, what);
    printf("       bands, first and last 10 s:");
    for (int k = 0; k < NFC; k++)
        printf(" %g %.0f/%.0f", FC[k], 10 * log10(band[0][k] + 1e-30), 10 * log10(band[1][k] + 1e-30));
    printf("\n");
}

/* The energy above 8 kHz (three high-passes) of x[0 .. n), in 2 ms windows, into db. */
#define CW (FS / 500)
static void hf_windows(const float *x, int n, double *db)
{
    double z[3] = {0}, p[3] = {0}, e = 0;
    const double a = exp(-2 * M_PI * 8000.0 / FS);
    for (int i = 0; i < n; i++) {
        double v = x[i];
        for (int k = 0; k < 3; k++) {                       /* y = a (y + v - v[-1]) */
            z[k] = a * (z[k] + v - p[k]);
            p[k] = v;
            v = z[k];
        }
        e += v * v;
        if (i % CW == CW - 1) {
            db[i / CW] = 10 * log10(e / CW + 1e-30);
            e = 0;
        }
    }
}

/* Engage FREEZE, hold it and let go, then engage again in each phase of letting go (the ramp out, the
 * fade, the ramp back to the knobs), under a steady two-note send, which holds no highs of its own: a click shows as a jump of the energy
 * above 8 kHz. In 2 ms windows, none from each change to 100 ms after it may be more than 15 dB over the
 * loudest window of the 0.5 s before it, and no step from one sample to the next may be 3 times the largest
 * of the steady sound's (the held chord beats, so is at times louder than the steady one). Built with the
 * ramps taken out (FX_FRZ_RAMP_S of one sample), the highs jump 31 dB and a step is 10 times. */
static void test_freeze_clicks(void)
{
    enum { T = 6 * FS };
    static float x[T], l[T], r[T];
    static double db[T / CW];
    /* on, off, on, ... (s), and the phase ROOM is in at each. A release's ramp out takes 30 ms, its fade 1 s
     * and its ramp back 50 ms */
    static const double AT[] = {1.0, 2.0, 2.5, 3.0, 3.01, 3.5, 4.555, 5.2};
    static const int IN[] = {FX_FRZ_OFF, FX_FRZ_HOLD, FX_FRZ_FADE, FX_FRZ_HOLD,
                             FX_FRZ_OUT, FX_FRZ_HOLD, FX_FRZ_BACK, FX_FRZ_HOLD};
    enum { NAT = sizeof AT / sizeof AT[0] };
    char what[200];
    int phases = 1;
    for (int i = 0; i < T; i++)
        x[i] = (float)(0.3 * sin(2 * M_PI * 220.0 * i / FS) + 0.2 * sin(2 * M_PI * 331.0 * i / FS));
    setup(&F, dl1, 100, 70);
    int t = 0;
    for (int k = 0; k <= NAT; k++) {
        const int to = k < NAT ? (int)(AT[k] * FS) : T;
        run(&F, x + t, to - t, l + t, r + t);
        t = to;
        if (k < NAT) {
            phases &= F.room.frz == IN[k];
            fxbus_freeze(&F, !(k & 1));
        }
    }
    check(phases, "FREEZE engaged from off, and again from the ramp out, the fade and the ramp back");
    for (int ch = 0; ch < 2; ch++) {
        const float *y = ch ? r : l;
        double step = 0, worst_step = 0, worst = -300;
        for (int i = FS / 2; i < FS; i++)
            step = fmax(step, fabs(y[i] - y[i - 1]));
        for (int i = FS; i < T; i++)
            worst_step = fmax(worst_step, fabs(y[i] - y[i - 1]));
        hf_windows(y, T, db);
        for (int k = 0; k < NAT; k++) {
            const int w = (int)(AT[k] * FS) / CW;
            double before = -300, after = -300;
            for (int i = w - 250; i < w; i++)
                before = fmax(before, db[i]);
            for (int i = w; i < w + 50; i++)
                after = fmax(after, db[i]);
            worst = fmax(worst, after - before);
        }
        snprintf(what, sizeof what, "FREEZE on and off, %c: highs rise at most %+.1f dB (under 15), steps %.2f x the steady (under 3)",
                 ch ? 'R' : 'L', worst, worst_step / step);
        check(worst < 15.0 && worst_step < 3.0 * step, what);
    }
}

/* Let go of a held tail with nothing coming in: it must fall 60 dB in 0.8 to 1.3 s. While held, what comes
 * in must not be heard at all, and RvDec and RvTone must wait for the release: two ROOMs, one with a send
 * and its knobs turned while held, put out the same samples. After the release the coefficients are
 * those of a ROOM set to the new knobs. */
static void test_freeze_release(void)
{
    static float x[FS], l[2][FS], r[2][FS];
    char what[200];
    rs = 21u;
    fill_room(&F, dl1, 73, 57);
    rs = 21u;
    fill_room(&G, dl2, 73, 57);
    fxbus_freeze(&F, 1);
    fxbus_freeze(&G, 1);
    run(&F, 0, FS / 2, 0, 0);
    run(&G, 0, FS / 2, 0, 0);
    fxbus_set(&F, FX_RV_DECAY, 127);
    fxbus_set(&F, FX_RV_TONE, 10);
    for (int i = 0; i < FS; i++)
        x[i] = 0.8f * rnd();
    run(&F, x, FS, l[0], r[0]);
    run(&G, 0, FS, l[1], r[1]);
    check(!memcmp(l[0], l[1], sizeof l[0]) && !memcmp(r[0], r[1], sizeof r[0]),
          "FREEZE held: the send is not heard, and RvDec and RvTone wait");

    const double held = rms_db(l[1], FS);
    int t60 = -1;
    fxbus_freeze(&G, 0);
    run(&G, 0, FS, l[1], r[1]);
    for (int i = 0; i + FS / 50 <= FS && t60 < 0; i += FS / 100)
        if (rms_db(l[1] + i, FS / 50) < held - 60)
            t60 = i;
    run(&G, 0, FS, l[0], r[0]);
    if (t60 < 0)
        for (int i = 0; i + FS / 50 <= FS && t60 < 0; i += FS / 100)
            if (rms_db(l[0] + i, FS / 50) < held - 60)
                t60 = FS + i;
    snprintf(what, sizeof what, "FREEZE let go: down 60 dB after %.2f s (0.8 to 1.3)", (double)t60 / FS);
    check(t60 >= 0.8 * FS && t60 <= 1.3 * FS, what);

    fxbus_freeze(&F, 0);
    run(&F, 0, 2 * FS, 0, 0);
    setup(&G, dl2, 127, 10);
    const fx_room_t *a = &F.room, *g = &G.room;
    check(a->frz == FX_FRZ_OFF && !memcmp(a->a, g->a, sizeof a->a) && !memcmp(a->c, g->c, sizeof a->c) &&
              a->tap_a == g->tap_a && a->tap_k == g->tap_k && a->out_gain == g->out_gain,
          "FREEZE ended: the coefficients are the knobs' again, bit for bit");
}

/* Freeze a silent ROOM: it stays idle and silent, with or without a send, and plays again after. */
static void test_freeze_silence(void)
{
    static float x[FS], l[FS], r[FS];
    setup(&F, dl1, 100, 70);
    fxbus_freeze(&F, 1);
    run(&F, 0, FS, l, r);
    int silent = 1;
    for (int i = 0; i < FS; i++)
        silent &= l[i] == 0.0f && r[i] == 0.0f;
    check(silent && F.room.quiet >= FX_RM_QUIET && F.room.frz == FX_FRZ_HOLD,
          "FREEZE of silence: silent, idle, held");
    rs = 31u;
    for (int i = 0; i < FS; i++)
        x[i] = 0.5f * rnd();
    run(&F, x, FS, l, r);
    for (int i = 0; i < FS; i++)
        silent &= l[i] == 0.0f && r[i] == 0.0f;
    check(silent, "  and a send into it is not heard");
    fxbus_freeze(&F, 0);
    run(&F, x, FS, l, r);
    run(&F, x, FS, l, r);                                   /* (the release ends at 1.1 s) */
    check(rms_db(l + FS / 2, FS / 2) > -30.0 && F.room.frz == FX_FRZ_OFF, "  let go: the reverb plays the send again");
}

/* Print the whole bus's host time per sample with ROOM at its busiest (information: not checked). */
static void info_host_time(void)
{
    float x[N], l[N], r[N];
    struct timespec a, b;
    setup(&F, dl1, 127, 115);
    rs = 3u;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int k = 0; k < 4000; k++) {
        send(x, (k % 100) * N, N, 100 * N);
        fxbus_process_st(&F, zero, zero, x, zero, l, r, N);
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("  info ROOM: %.1f ns per sample (the whole fxbus, host)\n",
           ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / (4000.0 * N));
    fxbus_freeze(&F, 1);
    run(&F, 0, FS, 0, 0);
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int k = 0; k < 4000; k++)
        fxbus_process_st(&F, zero, zero, zero, zero, l, r, N);
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("  info ROOM frozen: %.1f ns per sample\n",
           ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / (4000.0 * N));
}

int main(void)
{
    printf("reverb (ROOM):\n");
    test_block_format();
    test_against_reference();
    test_decay_times();
    test_level_zero();
    test_hot_send();
    test_knobs_while_playing();
    test_mono();
    test_freeze_hold(73, 57);
    test_freeze_hold(127, 115);
    test_freeze_clicks();
    test_freeze_release();
    test_freeze_silence();
    info_host_time();
    printf("reverb: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
