/* SPDX-License-Identifier: GPL-3.0-only */
/* The FM engine (dsp/fm.c): its chords, its ends, its slides, block sizes, every knob, aliasing and the accent. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define X0X_DSP_TABLES_DEFINE
#include "fm.h"

static int fails;
static void check(int ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}

#define SR 44100.0
#define NFFT 8192
#define NBUF 44100
#define ALIAS_BOUND 0.1     /* -10 dB above 16 kHz at note 120 (without fm.c's caps it is -5 dB) */
static fm_t s;
static float buf[NBUF], buf2[NBUF], buf3[NBUF];

static void run(float *out, int n, int blk)
{
    int i;
    for (i = 0; i < n; i += blk)
        fm_render(&s, out + i, n - i < blk ? n - i : blk);
}

/* a held, plain voice: no envelope on the index, no feedback, no detune, full sustain */
static void plain(void)
{
    fm_init(&s);
    fm_set(&s, FM_MOD, 1);
    fm_set(&s, FM_INDEX, 0);
    fm_set(&s, FM_IENV, 0);
    fm_set(&s, FM_FDBK, 0);
    fm_set(&s, FM_DETUNE, 0);
    fm_set(&s, FM_DRIFT, 0);
    fm_set(&s, FM_SUSTAIN, 127);
    fm_set(&s, FM_ATTACK, 0);
}

/* the power spectrum of NFFT samples under a Hann window */
static double pw[NFFT / 2];
static void spectrum(const float *x)
{
    int k, i;
    for (k = 0; k < NFFT / 2; k++) {
        const double w = 2.0 * M_PI * k / NFFT, c = 2.0 * cos(w);
        double s1 = 0.0, s2 = 0.0;
        for (i = 0; i < NFFT; i++) {
            const double v = x[i] * (0.5 - 0.5 * cos(2.0 * M_PI * i / NFFT)) + c * s1 - s2;
            s2 = s1;
            s1 = v;
        }
        pw[k] = s1 * s1 + s2 * s2 - c * s1 * s2;
    }
}
static double band(double lo, double hi)
{
    double e = 0.0;
    int k;
    for (k = 0; k < NFFT / 2; k++)
        if (k * SR / NFFT >= lo && k * SR / NFFT < hi)
            e += pw[k];
    return e;
}
static double rms(const float *x, int n)
{
    double e = 0.0;
    int i;
    for (i = 0; i < n; i++)
        e += (double)x[i] * x[i];
    return sqrt(e / n);
}

/* index 0: each SHAPE is its notes and nothing else */
static void shapes(void)
{
    static const int iv[5][4] = {{0, 3, 7, -1}, {0, 3, 7, 10}, {0, 7, 12, -1}, {0, 5, 7, -1}, {0, 1, 7, -1}};
    static const char *const name[5] = {"Min", "m7", "5th", "Sus4", "Phryg"};
    int sh, j;
    for (sh = 0; sh < 5; sh++) {
        double total, in = 0.0, least = 1e30, most = 0.0;
        char t[80];
        plain();
        fm_set(&s, FM_SHAPE, sh);
        fm_note_on(&s, 69, 0, 0);
        run(buf, 4096 + NFFT, 64);
        spectrum(buf + 4096);
        total = band(0.0, SR);
        for (j = 0; j < 4 && iv[sh][j] >= 0; j++) {
            const double f = 440.0 * pow(2.0, iv[sh][j] / 12.0), e = band(f - 11.0, f + 11.0);
            in += e;
            least = e < least ? e : least;
            most = e > most ? e : most;
        }
        snprintf(t, sizeof t, "%s: its notes, evenly, and nothing else (%.5f of the energy, spread %.2f)",
                 name[sh], in / total, most / least);
        check(in / total > 0.999 && most / least < 1.2, t);
    }
}

static void release(void)
{
    int i, quiet = 1;
    plain();
    fm_set(&s, FM_RELEASE, 20);
    fm_note_on(&s, 57, 0, 0);
    run(buf, 4410, 64);
    check(rms(buf, 4410) > 0.05, "a held note sounds");
    fm_note_off(&s);
    run(buf, NBUF, 64);
    for (i = NBUF / 2; i < NBUF; i++)
        quiet &= buf[i] == 0.0f;
    check(quiet && s.idle, "released, it falls silent");
    run(buf, NBUF, 64);
    for (i = 0; i < NBUF; i++)
        quiet &= buf[i] == 0.0f;
    check(quiet, "and stays silent");
}

static void slide(void)
{
    float before, ienv, g0, g1;
    fm_init(&s);
    fm_set(&s, FM_SUSTAIN, 100);
    fm_set(&s, FM_IDECAY, 100);
    fm_note_on(&s, 45, 0, 0);
    run(buf, 22050, 64);
    before = s.amp, ienv = s.ienv, g0 = s.g[0];
    fm_note_on(&s, 57, 0, 1);
    run(buf, 441, 64);
    g1 = s.g[0];
    check(s.ienv < ienv && s.amp <= before * 1.001f && s.stage != FM_ENV_ATTACK, "a slide retriggers neither envelope");
    check(g1 > g0 * 1.05f && g1 < g0 * 1.9f, "10 ms into a slide of an octave the pitch is on its way");
    run(buf, 22050, 64);
    check(fabsf(s.g[0] / (2.0f * g0) - 1.0f) < 0.001f, "and it arrives");
    fm_note_on(&s, 45, 0, 0);
    check(s.ienv == 1.0f && s.stage == FM_ENV_ATTACK && s.g[0] == s.g_to[0], "a note that does not slide starts again");
    fm_note_off(&s);
    fm_note_on(&s, 57, 0, 1);
    check(s.stage == FM_ENV_ATTACK && s.g[0] == s.g_to[0], "a slide with no note held starts a new one");
}

/* the same samples whatever the block sizes: notes, a slide, an accent, DRIFT, a release */
static void play(float *out, int blk)
{
    int at = 0;
    fm_init(&s);
    fm_start(&s, FM_PAD);
    fm_set(&s, FM_DRIFT, 127);
    fm_set(&s, FM_ATTACK, 40);
    fm_note_on(&s, 50, 0, 0);
    run(out + at, 9000, blk), at += 9000;
    fm_note_on(&s, 57, 1, 1);
    run(out + at, 9001, blk), at += 9001;
    fm_note_off(&s);
    run(out + at, 5003, blk), at += 5003;
    fm_note_on(&s, 38, 0, 0);
    run(out + at, NBUF - at, blk);
}
static void blocks(void)
{
    play(buf, 1);
    play(buf2, 37);
    play(buf3, 256);
    check(!memcmp(buf, buf2, sizeof buf) && !memcmp(buf, buf3, sizeof buf), "the same samples in blocks of 1, 37, 256");
}

static int bounded(float *peak)
{
    int i;
    run(buf, 2048, 64);
    for (i = 0; i < 2048; i++) {
        if (!isfinite(buf[i]) || fabsf(buf[i]) > 1.7f)
            return 0;
        if (fabsf(buf[i]) > *peak)
            *peak = fabsf(buf[i]);
    }
    return 1;
}
static void knobs(void)
{
    static const int notes[5] = {0, 24, 60, 96, 127};
    uint32_t rng = 12345u;
    float peak = 0.0f;
    int i, v, k, ok = 1;
    char t[80];
    for (i = 0; i < FM_NPARAMS; i++)
        for (v = 0; v <= fm_param(i)->max; v++) {
            fm_init(&s);
            fm_set(&s, FM_SUSTAIN, 127);
            fm_set(&s, i, v);
            fm_note_on(&s, notes[(i + v) % 5], v & 1, 0);
            ok &= bounded(&peak);
        }
    for (k = 0; k < 400; k++) {                     /* and all of them anywhere, turned while it plays */
        fm_init(&s);
        fm_note_on(&s, notes[k % 5], k & 1, 0);
        for (v = 0; v < 3; v++) {
            for (i = 0; i < FM_NPARAMS; i++) {
                rng = rng * 1664525u + 1013904223u;
                fm_set(&s, i, (rng >> 24) % 3 == 0 ? fm_param(i)->max : (int)((rng >> 8) % (fm_param(i)->max + 1u)));
            }
            fm_note_on(&s, notes[(k + v) % 5], v & 1, 1);
            ok &= bounded(&peak);
        }
    }
    snprintf(t, sizeof t, "every knob, alone and together: finite and bounded (peak %.2f)", peak);
    check(ok, t);
}

/* note 120 at full Index, IEnv and Fdbk: what is left above 16 kHz */
static void aliasing(void)
{
    double worst = 0.0;
    int m, worst_m = 0;
    char t[100];
    for (m = 0; m <= fm_param(FM_MOD)->max; m++) {
        double part;
        plain();
        fm_set(&s, FM_MOD, m);
        fm_set(&s, FM_SHAPE, 0);                    /* (its carriers, 8.4 to 12.5 kHz, are under 16 kHz) */
        fm_set(&s, FM_INDEX, 127);
        fm_set(&s, FM_IENV, 127);
        fm_set(&s, FM_FDBK, 127);
        fm_note_on(&s, 120, 1, 0);
        run(buf, 4096 + NFFT, 64);
        spectrum(buf + 4096);
        part = band(16000.0, SR) / band(0.0, SR);
        if (part > worst)
            worst = part, worst_m = m;
    }
    snprintf(t, sizeof t, "note 120, all up: at most %.1f dB of it above 16 kHz (Mod %s)", 10.0 * log10(worst + 1e-30),
             fm_param(FM_MOD)->names[worst_m]);
    check(worst < ALIAS_BOUND, t);
}

static void accent(void)
{
    double a, b, da = 0.0, db = 0.0;
    char t[100];
    int i;
    fm_init(&s);
    fm_note_on(&s, 57, 0, 0);
    run(buf, 4410, 64);
    fm_init(&s);
    fm_note_on(&s, 57, 1, 0);
    run(buf2, 4410, 64);
    a = rms(buf, 4410), b = rms(buf2, 4410);
    for (i = 1; i < 4410; i++) {                    /* the slope's share of the energy: how bright */
        da += (double)(buf[i] - buf[i - 1]) * (buf[i] - buf[i - 1]);
        db += (double)(buf2[i] - buf2[i - 1]) * (buf2[i] - buf2[i - 1]);
    }
    da = sqrt(da / 4409) / a, db = sqrt(db / 4409) / b;
    snprintf(t, sizeof t, "an accent is louder (%.2fx) and brighter (%.2fx)", b / a, db / da);
    check(b > 1.25 * a && b < 1.45 * a && db > 1.1 * da, t);
}

int main(void)
{
    shapes();
    release();
    slide();
    blocks();
    knobs();
    aliasing();
    accent();
    return fails ? 1 : 0;
}
