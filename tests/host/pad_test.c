/* SPDX-License-Identifier: GPL-3.0-only */
/* The PAD (dsp/stab.c, STAB_KIND_PAD): NOISE crossfades the chord away, DRIFT moves the filter and rests at
 * 0, RISE comes up over its bars at the tempo and only a new note restarts it, a released note falls silent,
 * a render does not depend on its block sizes, and no setting of the knobs makes it blow up. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define X0X_DSP_TABLES_DEFINE               /* the tables fxbus.c holds in the firmware */
#include "stab.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define SR 44100
#define RISEN 0xFFFFFFFFu
static float buf[SR * 12], ref[SR * 12];

static uint32_t rng = 0x2545F491u;
static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

/* the magnitude at f Hz in x[0..n), Hann windowed (Goertzel) */
static double mag(const float *x, int n, double f)
{
    double c = 2.0 * cos(2.0 * M_PI * f / SR), s1 = 0.0, s2 = 0.0;
    int i;
    for (i = 0; i < n; i++) {
        double w = 0.5 - 0.5 * cos(2.0 * M_PI * i / (n - 1)), s0 = w * x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) * 4.0 / n;
}

static double rms(const float *x, int n)
{
    double e = 0.0;
    int i;
    for (i = 0; i < n; i++)
        e += (double)x[i] * x[i];
    return sqrt(e / n);
}

/* a plain, open PAD: the notes come through unfiltered and clean, at once and still */
static void plain(stab_t *s)
{
    stab_init_pad(s);
    stab_set(s, STAB_CUTOFF, 127);
    stab_set(s, STAB_RESO, 0);
    stab_set(s, STAB_ENVMOD, 0);
    stab_set(s, STAB_ATTACK, 0);
    stab_set(s, STAB_DETUNE, 0);
    stab_set(s, STAB_VOLUME, 127);
    stab_set(s, PAD_DRIFT, 0);
}

static void test_params(void)
{
    static stab_t s;
    int i;
    CHECK(pad_nparams() == 15 && stab_nparams() == 12 && PAD_DRIFT == 12 && PAD_RISE == 14, "the knobs' numbers");
    for (i = 0; i < STAB_NPARAMS; i++)
        CHECK(!strcmp(pad_param(i)->name, stab_param(i)->name) && pad_param(i)->max == stab_param(i)->max,
              "knob %d: the STAB's %s", i, stab_param(i)->name);
    CHECK(!pad_param(PAD_NPARAMS) && !stab_param(PAD_DRIFT), "no knobs past the last");
    CHECK(pad_param(PAD_RISE)->max == 5 && pad_param(PAD_RISE)->def == 0 && !strcmp(pad_param(PAD_RISE)->names[0], "Off") &&
          !strcmp(pad_param(PAD_RISE)->names[5], "16"), "Rise: Off to 16 bars, Off");
    stab_init(&s);                                  /* a STAB has none of the PAD's knobs */
    stab_set(&s, PAD_DRIFT, 100);
    stab_set(&s, PAD_NOISE, 100);
    stab_set(&s, PAD_RISE, 4);
    CHECK(s.drift == 0.0f && s.noise == 0.0f && s.rise_k == 0.0f && s.lfo_inc == 0 && !stab_get(&s, PAD_NOISE),
          "a STAB ignores the PAD's knobs");
    stab_init_pad(&s);
    for (i = 0; i < PAD_NPARAMS; i++)
        CHECK(stab_get(&s, i) == pad_param(i)->def, "PAD knob %d at its default", i);
    printf("  the knobs: the STAB's twelve and three of its own: checked\n");
}

static void test_noise(void)
{
    static const int notes[4] = {0, 3, 7, 10};      /* m7 */
    static stab_t s;
    double lo = 1e9, hi = 0.0, n_hi = 0.0, level;
    int k, st, diff;
    plain(&s);
    stab_note_on(&s, 57, 0, 0);                     /* A3, 220 Hz */
    stab_render(&s, buf, SR + SR / 2);
    level = rms(buf + SR / 2, SR);
    for (k = 0; k < 4; k++)
        lo = fmin(lo, mag(buf + SR / 2, SR, 220.0 * pow(2.0, notes[k] / 12.0)));
    for (st = 1; st < 12; st++)
        if (st != 3 && st != 7 && st != 10)
            hi = fmax(hi, mag(buf + SR / 2, SR, 220.0 * pow(2.0, st / 12.0)));
    CHECK(lo > 0.02 && lo > 20.0 * hi, "NOISE 0: weakest chord note %.4f, strongest other %.4f", lo, hi);

    plain(&s);
    stab_set(&s, PAD_NOISE, 127);
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, ref, SR + SR / 2);
    for (k = 0; k < 4; k++)
        n_hi = fmax(n_hi, mag(ref + SR / 2, SR, 220.0 * pow(2.0, notes[k] / 12.0)));
    CHECK(n_hi < 0.2 * lo, "NOISE 127: a chord note at %.4f (the chord's weakest was %.4f)", n_hi, lo);
    CHECK(rms(ref + SR / 2, SR) > 0.25 * level, "NOISE 127 is heard: %.4f against the chord's %.4f",
          rms(ref + SR / 2, SR), level);
    plain(&s);                                      /* another note, another shape: the very same noise */
    stab_set(&s, PAD_NOISE, 127);
    stab_set(&s, STAB_SHAPE, STAB_FIFTH);
    stab_note_on(&s, 40, 0, 0);
    stab_render(&s, buf, SR + SR / 2);
    for (k = 0, diff = 0; k < SR + SR / 2; k++)
        diff += buf[k] != ref[k];
    CHECK(!diff, "NOISE 127: the note shows in %d samples", diff);
    printf("  NOISE: the chord at 0, none of it at 127: checked\n");
}

/* the root's tenth harmonic (1100 Hz: no other chord note has one near) in 20 quarter seconds of a held
 * chord: the most over the least */
static double sweep_of(int drift)
{
    static stab_t s;
    double lo = 1e9, hi = 0.0;
    int k;
    plain(&s);
    stab_set(&s, STAB_CUTOFF, 64);
    stab_set(&s, PAD_DRIFT, drift);
    stab_note_on(&s, 45, 0, 0);                     /* A2, 110 Hz */
    stab_render(&s, buf, SR / 2);
    for (k = 0; k < 20; k++) {
        double m;
        stab_render(&s, buf, SR / 4);
        m = mag(buf, SR / 4, 1100.0);
        lo = fmin(lo, m);
        hi = fmax(hi, m);
    }
    return hi / lo;
}

static void test_drift(void)
{
    static stab_t s;
    double still = sweep_of(0), moving = sweep_of(127), hz0, hz1;
    CHECK(still < 1.05, "DRIFT 0 moves: the harmonic %.3f times", still);
    CHECK(moving > 4.0, "DRIFT 127 is still: the harmonic %.3f times", moving);
    stab_init_pad(&s);
    stab_set(&s, PAD_DRIFT, 1);
    hz0 = s.lfo_inc * (double)SR / 4294967296.0;
    stab_set(&s, PAD_DRIFT, 127);
    hz1 = s.lfo_inc * (double)SR / 4294967296.0;
    CHECK(hz0 > 0.049 && hz0 < 0.052 && hz1 > 0.495 && hz1 < 0.505, "the LFO's rate %.4f .. %.4f Hz", hz0, hz1);
    {                                               /* it runs from init, sounding or not */
        const uint32_t was = s.lfo;
        stab_render(&s, buf, 1000);
        CHECK(s.idle && s.lfo == was + 1000u * s.lfo_inc, "the LFO runs on in silence");
    }
    printf("  DRIFT: %.3f at 0, a harmonic %.0f times at 127, %.2f to %.2f Hz: checked\n", still, moving, hz0, hz1);
}

/* samples until the riser is up, from where it is, in blocks of 64; -1: not within max */
static int rise_end(stab_t *s, int max)
{
    int t;
    for (t = 0; t < max; t += 64) {
        if (s->rise == RISEN)
            return t;
        stab_render(s, buf, 64);
    }
    return -1;
}

static double risen(const stab_t *s) { return s->rise / 4294967295.0; }

static void test_rise(void)
{
    static const int BARS[5] = {1, 2, 4, 8, 16};
    static stab_t s, o;
    const int bar = SR * 2;                         /* at 120 BPM */
    double full, worst = 0.0;
    float last;
    int k, i, at, want;

    for (k = 0; k < 5; k++) {                       /* N bars at the tempo, whatever it is */
        static const float BPM[3] = {20.0f, 127.5f, 275.0f};
        for (i = 0; i < 3; i++) {
            plain(&s);
            stab_set(&s, PAD_RISE, k + 1);
            stab_set_bpm(&s, BPM[i]);
            stab_note_on(&s, 57, 0, 0);
            want = (int)(BARS[k] * 240.0 / BPM[i] * SR);
            at = rise_end(&s, want + want / 10);
            CHECK(at >= 0 && abs(at - want) < want * 0.002 + 64, "%d bars at %.1f BPM: up after %d samples, not %d",
                  BARS[k], (double)BPM[i], at, want);
        }
    }

    plain(&o);                                      /* the level: a bar's riser against the same note without */
    plain(&s);
    stab_set(&s, STAB_CUTOFF, 100);
    stab_set(&o, STAB_CUTOFF, 100);
    stab_set(&s, PAD_RISE, 1);
    stab_set_bpm(&s, 120.0f);
    stab_note_on(&s, 57, 0, 0);
    stab_note_on(&o, 57, 0, 0);
    stab_render(&s, buf, bar + SR);
    stab_render(&o, ref, bar + SR);
    full = rms(ref + bar / 2, SR / 10);
    CHECK(buf[0] == 0.0f && rms(buf, SR / 10) < 0.01 * full, "a riser starts at %.5f against %.4f", rms(buf, SR / 10), full);
    CHECK(rms(buf + bar / 2, SR / 10) < 0.4 * full && rms(buf + bar / 2, SR / 10) > 0.05 * full,
          "half way: %.4f against %.4f", rms(buf + bar / 2, SR / 10), full);
    for (i = bar + SR / 10; i < bar + SR; i++)
        worst = fmax(worst, fabs(buf[i] - ref[i]));
    CHECK(worst < 0.01 * full, "after its bar the riser is the plain note: %.5f apart", worst);

    plain(&s);                                      /* the tempo changes half way: the rest at the new one */
    stab_set(&s, PAD_RISE, 3);                      /* 4 bars: 8 s at 120 */
    stab_set_bpm(&s, 120.0f);
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, buf, 4 * SR);
    CHECK(fabs(risen(&s) - 0.5) < 0.002, "half way at %.4f", risen(&s));
    stab_set_bpm(&s, 240.0f);
    stab_render(&s, buf, 64);
    CHECK(fabs(risen(&s) - 0.5) < 0.002, "a tempo change jumps to %.4f", risen(&s));
    at = rise_end(&s, 3 * SR);
    CHECK(abs(at + 64 - 2 * SR) < 400, "the other 2 bars at 240 BPM: %d samples", at + 64);

    plain(&s);                                      /* a slid note carries on; a new one starts again */
    stab_set(&s, PAD_RISE, 3);
    stab_set_bpm(&s, 120.0f);
    stab_note_on(&s, 45, 0, 0);
    stab_render(&s, buf, 2 * SR);                   /* (a tie sends nothing: the note holds) */
    CHECK(fabs(risen(&s) - 0.25) < 0.002, "a quarter up at %.4f", risen(&s));
    stab_note_on(&s, 57, 0, 1);
    CHECK(fabs(risen(&s) - 0.25) < 0.002, "a slide restarts the riser");
    stab_render(&s, buf, 2 * SR);
    CHECK(fabs(risen(&s) - 0.5) < 0.002, "and it carries on, %.4f", risen(&s));
    stab_note_on(&s, 45, 0, 0);
    CHECK(s.rise == 0, "a new note starts it again");
    stab_render(&s, buf, SR);
    stab_note_off(&s);
    stab_note_on(&s, 52, 0, 1);
    CHECK(s.rise == 0, "a slide after a release is a new note");

    plain(&s);                                      /* a new riser over a tail: down in ms, not in a step */
    stab_set(&s, PAD_RISE, 1);
    stab_set_bpm(&s, 120.0f);
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, buf, bar + SR);
    stab_note_off(&s);
    stab_render(&s, buf, 1000);
    last = s.gain;
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, buf, 1);
    CHECK(s.gain > 0.98f * last, "a retriggered riser's gain steps from %.3f to %.3f", (double)last, (double)s.gain);

    plain(&s);                                      /* Off: all there at once; turned on while held, it waits */
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, buf, SR);
    CHECK(rms(buf + SR / 2, SR / 10) > 0.9 * full, "Rise Off is not at full level");
    stab_set(&s, PAD_RISE, 5);
    stab_render(&s, buf, SR);
    CHECK(s.rise == RISEN && rms(buf + SR / 2, SR / 10) > 0.9 * full, "Rise turned on under a held note drops it");
    stab_note_on(&s, 57, 0, 0);
    CHECK(s.rise == 0, "the next note rises");
    plain(&s);                                      /* Off part way ends it; on again under the note, no drop */
    stab_set(&s, PAD_RISE, 1);
    stab_set_bpm(&s, 120.0f);
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, buf, bar / 2);
    stab_set(&s, PAD_RISE, 0);
    stab_render(&s, buf, SR / 10);
    stab_set(&s, PAD_RISE, 2);
    stab_render(&s, buf, SR);
    CHECK(s.rise == RISEN && rms(buf + SR / 2, SR / 10) > 0.9 * full, "Rise off and on again drops the held note");
    printf("  RISE: its bars at the tempo, from silence, slides carry on: checked\n");
}

static void test_noise_glide(void)
{
    static stab_t s;
    plain(&s);
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, buf, SR / 10);
    stab_set(&s, PAD_NOISE, 127);
    stab_render(&s, buf, 1);
    CHECK(s.noise_at > 0.0f && s.noise_at < 0.01f, "NOISE steps to %.3f in a sample", (double)s.noise_at);
    stab_render(&s, buf, SR / 10);
    CHECK(s.noise_at > 0.99f, "NOISE is at %.3f after 100 ms", (double)s.noise_at);
    stab_set(&s, PAD_NOISE, 0);
    stab_render(&s, buf, SR);
    CHECK(s.noise_at == 0.0f, "NOISE back to 0 stays at %g", (double)s.noise_at);
    printf("  NOISE moves without steps: checked\n");
}

static void test_release(void)
{
    static stab_t s;
    int i, n, idle_at = -1;
    stab_init_pad(&s);
    stab_set(&s, PAD_NOISE, 64);
    stab_set(&s, STAB_RELEASE, 40);
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, buf, SR);
    CHECK(!s.idle && rms(buf + SR / 2, SR / 2) > 0.005, "sounding while held");
    stab_note_off(&s);
    for (n = 0; n < SR * 2 && idle_at < 0; n += 64) {
        stab_render(&s, buf, 64);
        if (s.idle)
            idle_at = n + 64;
    }
    CHECK(idle_at > 0 && idle_at < SR, "idle %d samples after the release", idle_at);
    stab_render(&s, buf, 1000);
    for (i = 0, n = 0; i < 1000; i++)
        n += buf[i] != 0.0f;
    CHECK(n == 0, "idle renders zeros (%d samples not)", n);
    CHECK(s.y4 == 0.0f && s.amp == 0.0f, "idle with a clean filter");
    stab_init_pad(&s);                              /* the factory's long release ends too */
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, buf, SR * 2);
    stab_note_off(&s);
    for (n = 0; n < 60 && !s.idle; n++)
        stab_render(&s, buf, SR);
    CHECK(s.idle, "the default PAD still sounds %d s after its release", n);
    printf("  a released note falls silent (the factory's after %d s): checked\n", n);
}

/* the same events at the same samples, rendered in blocks of `blk` (0: random 1..256) */
static void run_events(stab_t *s, float *out, int total, int blk)
{
    static const struct { int at, what, a, b, c; } EV[] = {
        {0, 3, PAD_DRIFT, 100, 0}, {0, 3, PAD_NOISE, 50, 0}, {0, 3, STAB_ATTACK, 20, 0}, {0, 3, STAB_RELEASE, 10, 0},
        {1001, 1, 57, 1, 0}, {5001, 1, 60, 0, 1}, {9000, 3, PAD_RISE, 1, 0}, {12003, 2, 0, 0, 0},
        {20000, 1, 48, 0, 0},                       /* (after silence: the LFO ran on) */
        {25000, 4, 275, 0, 0}, {26007, 3, PAD_NOISE, 127, 0}, {30000, 1, 55, 1, 1}, {33000, 3, PAD_DRIFT, 30, 0},
        {36000, 4, 90, 0, 0}, {40001, 1, 62, 0, 0}, {44000, 3, PAD_RISE, 0, 0}, {47000, 2, 0, 0, 0}};
    int t = 0, e = 0, ne = (int)(sizeof EV / sizeof EV[0]);
    stab_init_pad(s);
    rng = 12345u;
    while (t < total) {
        int n = blk ? blk : 1 + (int)(rnd() % 256);
        while (e < ne && EV[e].at <= t) {
            if (EV[e].what == 1)
                stab_note_on(s, EV[e].a, EV[e].b, EV[e].c);
            else if (EV[e].what == 2)
                stab_note_off(s);
            else if (EV[e].what == 3)
                stab_set(s, EV[e].a, EV[e].b);
            else
                stab_set_bpm(s, (float)EV[e].a);
            e++;
        }
        if (e < ne && n > EV[e].at - t)
            n = EV[e].at - t;                       /* a block ends where the next event falls */
        if (n > total - t)
            n = total - t;
        stab_render(s, out + t, n);
        t += n;
    }
}

static void test_blocks(void)
{
    static stab_t s;
    static const int BLK[] = {1, 7, 64, 0};
    int i, k, diff;
    run_events(&s, ref, 60000, 256);
    CHECK(rms(ref + 13000, 6000) < rms(ref + 6000, 5000), "the voice rests in the middle");
    for (k = 0; k < (int)(sizeof BLK / sizeof BLK[0]); k++) {
        run_events(&s, buf, 60000, BLK[k]);
        for (i = 0, diff = -1; i < 60000 && diff < 0; i++)
            if (memcmp(&ref[i], &buf[i], sizeof ref[i]))
                diff = i;
        CHECK(diff < 0, "blocks of %d differ from 256 at sample %d", BLK[k], diff);
    }
    printf("  the same samples whatever the block sizes: checked\n");
}

static void test_knobs(void)
{
    static stab_t s;
    float peak = 0.0f, dflt = 0.0f;
    int i, n, bad = 0;
    stab_init_pad(&s);                              /* the default PAD's level */
    stab_note_on(&s, 57, 1, 0);
    stab_render(&s, buf, SR * 4);
    for (i = 0; i < SR * 4; i++)
        dflt = fmaxf(dflt, fabsf(buf[i]));
    CHECK(dflt > 0.1f && dflt < 1.0f, "the default PAD's peak %.3f", (double)dflt);
    stab_init_pad(&s);
    rng = 99u;
    for (n = 0; n < 6000; n++) {                    /* every knob anywhere, any note and tempo, held or not */
        int p = (int)(rnd() % PAD_NPARAMS), len = 1 + (int)(rnd() % 256);
        stab_set(&s, p, (int)(rnd() % (pad_param(p)->max + 1u)));
        if (!(rnd() % 3))
            stab_note_on(&s, (int)(rnd() % 128), rnd() & 1, rnd() & 1);
        else if (!(rnd() % 7))
            stab_note_off(&s);
        if (!(rnd() % 11))
            stab_set_bpm(&s, (float)(rnd() % 400));
        stab_render(&s, buf, len);
        for (i = 0; i < len; i++) {
            if (!isfinite(buf[i]))
                bad++;
            peak = fmaxf(peak, fabsf(buf[i]));
        }
    }
    CHECK(!bad, "%d samples not finite", bad);
    CHECK(peak < 4.0f, "peak %.2f", (double)peak);
    printf("  knobs anywhere: finite, peak %.2f (default PAD %.2f): checked\n", (double)peak, (double)dflt);
}

int main(void)
{
    CHECK(sizeof(stab_t) <= 400, "stab_t %zu B", sizeof(stab_t));
    test_params();
    test_noise();
    test_noise_glide();
    test_drift();
    test_rise();
    test_release();
    test_blocks();
    test_knobs();
    printf("pad: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
