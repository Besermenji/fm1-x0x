/* SPDX-License-Identifier: GPL-3.0-only */
/* The SUB (dsp/sub.c): REESE 0 is a bare sine and 127 two saws beating, as loud as each other; a slide glides
 * over GLIDE without retriggering and a new note does retrigger; DRIVE 0 is bypass and a driven note has no DC;
 * a released note falls silent, a render does not depend on its block sizes, and no setting blows up. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define X0X_DSP_TABLES_DEFINE               /* the tables fxbus.c holds in the firmware */
#include "sub.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define SR 44100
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

static double hz(int note) { return 440.0 * pow(2.0, (note - 69) / 12.0); }
static double hz_now(const sub_t *s) { return (double)(s->inc + s->off) * SR; }

static void test_params(void)
{
    static const char *const N[] = {"Reese", "Detune", "Cutoff", "Reso", "Attack", "Decay", "Sustn", "Rel",
                                    "Glide", "EnvMod", "Drive", "Volume"};
    static sub_t s;
    int i;
    CHECK(sub_nparams() == 12 && SUB_NPARAMS == 12 && !sub_param(SUB_NPARAMS) && !sub_param(-1), "twelve knobs");
    sub_init(&s);
    for (i = 0; i < SUB_NPARAMS; i++) {
        CHECK(!strcmp(sub_param(i)->name, N[i]) && sub_param(i)->max == 127, "knob %d is %s", i, N[i]);
        CHECK(sub_get(&s, i) == sub_param(i)->def, "knob %d at its default", i);
        sub_set(&s, i, 999);
        CHECK(sub_get(&s, i) == 127, "knob %d clamps", i);
    }
    sub_init(&s);
    CHECK(sub_get(&s, SUB_REESE) == 0 && s.saw_to == 0.0f && s.sine_to == 1.0f && !s.drive_on && s.idle,
          "the factory SUB: the sine, no drive, silent");
    printf("  the knobs: checked\n");
}

static void test_reese(void)
{
    static sub_t s;
    const double f = hz(36), up = f * pow(2.0, 20.0 / 1200.0), down = f * pow(2.0, -20.0 / 1200.0);
    double fund, h, worst = 0.0, level[3], u, d;
    int k, i;
    sub_init(&s);                                   /* REESE 0: the note and nothing else */
    sub_note_on(&s, 36, 0, 0);
    sub_render(&s, buf, SR * 5);
    fund = mag(buf + SR, SR * 4, f);
    for (k = 2; k <= 12; k++) {
        h = mag(buf + SR, SR * 4, f * k);
        worst = h > worst ? h : worst;
    }
    CHECK(fund > 0.1 && worst < fund * 0.003, "the sine: %.4f at the note, %.6f at a harmonic", fund, worst);

    sub_init(&s);                                   /* 127, wide apart: two saws, each with its harmonics */
    sub_set(&s, SUB_REESE, 127);
    sub_set(&s, SUB_DETUNE, 127);
    sub_set(&s, SUB_CUTOFF, 127);
    sub_note_on(&s, 36, 0, 0);
    sub_render(&s, buf, SR * 9);
    u = mag(buf + SR, SR * 8, up * 3);
    d = mag(buf + SR, SR * 8, down * 3);
    CHECK(u > 0.01 && d > 0.01, "the third harmonics of both saws: %.4f, %.4f", u, d);
    CHECK(mag(buf + SR, SR * 8, f * 3) < 0.2 * u, "nothing between them");

    for (k = 0; k < 3; k++) {                       /* as loud as each other, in the SUB's own octave */
        sub_init(&s);
        sub_set(&s, SUB_REESE, k == 0 ? 0 : k == 1 ? 64 : 127);
        sub_set(&s, SUB_ENVMOD, 0);
        sub_note_on(&s, 30, 0, 0);
        sub_render(&s, buf, SR * 11);
        level[k] = 20.0 * log10(rms(buf + SR, SR * 10));
    }
    CHECK(fabs(level[1] - level[0]) < 1.5 && fabs(level[2] - level[0]) < 1.5,
          "REESE 0, 64, 127 at %.1f, %.1f, %.1f dB", level[0], level[1], level[2]);

    sub_init(&s);                                   /* turned while a note holds: glided */
    sub_note_on(&s, 36, 0, 0);
    sub_render(&s, buf, 1000);
    sub_set(&s, SUB_REESE, 127);
    sub_render(&s, buf, 1);
    CHECK(s.saw_g > 0.0f && s.saw_g < 0.01f && s.sine_g > 0.99f, "REESE steps in a sample");
    sub_render(&s, buf, SR / 10);
    CHECK(s.saw_g > 0.99f && s.sine_g < 0.01f, "REESE is there after 100 ms");
    sub_set(&s, SUB_REESE, 0);
    for (i = 0; i < 2; i++)
        sub_render(&s, buf, SR);
    CHECK(s.saw_g == 0.0f, "back at the sine the saws are gone: %g", (double)s.saw_g);
    u = s.ph_up;
    sub_render(&s, buf, 1000);
    CHECK((double)s.ph_up == u && s.y4 == 0.0f, "at the sine the saws and the filter rest");
    sub_set(&s, SUB_REESE, 127);
    sub_render(&s, buf, 1000);
    CHECK((double)s.ph_up != u && s.y4 != 0.0f, "and come back");
    printf("  REESE: checked\n");
}

static void test_glide(void)
{
    static sub_t s;
    static const int G[] = {0, 55, 127};
    int k, n;
    float amp, fenv;
    for (k = 0; k < 3; k++) {
        const double ms = 10.0 * pow(100.0, G[k] / 127.0), a = hz(36), b = hz(48);
        sub_init(&s);
        sub_set(&s, SUB_GLIDE, G[k]);
        sub_note_on(&s, 36, 0, 0);
        sub_render(&s, buf, SR);
        amp = s.amp, fenv = s.fenv;
        sub_note_on(&s, 48, 0, 1);
        CHECK(s.stage == SUB_ENV_DECAY && s.amp == amp && s.fenv == fenv, "a slide must not retrigger");
        CHECK(fabs(hz_now(&s) - a) < 0.01, "a slide starts at %.2f Hz, not %.2f", hz_now(&s), a);
        for (n = 0; n < SR * 2 && hz_now(&s) < a + 0.95 * (b - a); n++)
            sub_render(&s, buf, 1);
        CHECK(fabs(n * 1000.0 / SR - ms) < ms * 0.1, "GLIDE %d: there in %.1f ms, not %.1f", G[k],
              n * 1000.0 / SR, ms);
        sub_render(&s, buf, SR * 4);
        CHECK(fabs(hz_now(&s) - b) < 0.001, "GLIDE %d ends at %.4f Hz, not %.4f", G[k], hz_now(&s), b);
    }
    sub_init(&s);
    sub_note_on(&s, 36, 0, 0);
    sub_render(&s, buf, SR);
    sub_note_on(&s, 48, 0, 0);                      /* a new note: there at once, envelopes from the top */
    CHECK(s.stage == SUB_ENV_ATTACK && s.fenv == 1.0f && fabs(hz_now(&s) - hz(48)) < 0.01, "a new note");
    sub_note_off(&s);
    sub_render(&s, buf, 100);
    sub_note_on(&s, 36, 0, 1);                      /* a slide with nothing held is a new note */
    CHECK(s.stage == SUB_ENV_ATTACK && fabs(hz_now(&s) - hz(36)) < 0.01, "a slide after a release");
    printf("  glide: checked\n");
}

static void test_drive(void)
{
    static sub_t s, t;
    double sum = 0.0, h0, h1;
    int i, r;
    sub_init(&s);                                   /* 0 is bypass: the stage is not run at all */
    sub_init(&t);
    t.shape.k = 50.0f;
    sub_note_on(&s, 36, 0, 0);
    sub_note_on(&t, 36, 0, 0);
    sub_render(&s, buf, SR);
    sub_render(&t, ref, SR);
    CHECK(!memcmp(buf, ref, SR * sizeof *buf), "DRIVE 0 runs the shaper");
    h0 = mag(buf + SR / 2, SR / 2, 3 * hz(36));
    sub_init(&s);
    sub_set(&s, SUB_DRIVE, 127);
    sub_note_on(&s, 36, 0, 0);
    sub_render(&s, buf, SR);
    h1 = mag(buf + SR / 2, SR / 2, 3 * hz(36));
    CHECK(h1 > 0.02 && h1 > 20.0 * h0, "DRIVE 127: the third harmonic %.5f against %.5f", h1, h0);
    for (r = 0; r <= 127; r += 127) {
        sub_init(&s);
        sub_set(&s, SUB_REESE, r);
        sub_set(&s, SUB_DRIVE, 127);
        sub_note_on(&s, 36, 0, 0);
        sub_render(&s, buf, SR * 9);
        for (i = SR, sum = 0.0; i < SR * 9; i++)
            sum += buf[i];
        CHECK(fabs(sum / (SR * 8)) < 0.005, "REESE %d driven: DC %.5f", r, sum / (SR * 8));
    }
    sub_init(&s);                                   /* off and on again under a held note: no old offset */
    sub_set(&s, SUB_REESE, 127);
    sub_set(&s, SUB_DRIVE, 127);
    sub_note_on(&s, 36, 0, 0);
    sub_render(&s, buf, SR);
    CHECK(s.dc != 0.0f, "a driven reese has something to block");
    sub_set(&s, SUB_DRIVE, 0);
    sub_render(&s, buf, SR / 10);
    sub_set(&s, SUB_DRIVE, 127);
    CHECK(s.dc == 0.0f, "DRIVE back on subtracts the old offset %.5f", (double)s.dc);
    printf("  drive: checked\n");
}

static void test_release(void)
{
    static sub_t s;
    int i, n, idle_at = -1;
    sub_init(&s);
    sub_set(&s, SUB_REESE, 64);
    sub_note_on(&s, 36, 1, 0);
    sub_render(&s, buf, SR);
    CHECK(!s.idle && rms(buf + SR / 2, SR / 2) > 0.05, "sounding while held");
    sub_note_off(&s);
    for (n = 0; n < SR && idle_at < 0; n += 64) {
        sub_render(&s, buf, 64);
        if (s.idle)
            idle_at = n;
    }
    CHECK(idle_at > 0 && idle_at < SR / 2, "idle %d samples after the release (short: no mud)", idle_at);
    sub_render(&s, buf, SR);
    for (i = 0, n = 0; i < SR; i++)
        n += buf[i] != 0.0f;
    CHECK(n == 0, "idle renders zeros (%d samples not)", n);
    CHECK(s.y4 == 0.0f && s.amp == 0.0f, "idle with a clean filter");
    printf("  release: checked\n");
}

/* notes, slides and knobs at fixed samples, rendered in blocks of blk (0: any size) */
static void run_events(sub_t *s, float *out, int total, int blk)
{
    static const struct { int at, what, a, b, c; } EV[] = {
        {0, 1, 36, 0, 0},      {4000, 1, 43, 1, 1},    {6001, 3, SUB_REESE, 127, 0}, {9000, 3, SUB_DRIVE, 90, 0},
        {12000, 2, 0, 0, 0},   {21003, 1, 31, 0, 0},   {24000, 3, SUB_CUTOFF, 100, 0}, {27000, 1, 38, 0, 1},
        {30000, 3, SUB_DETUNE, 127, 0}, {34000, 2, 0, 0, 0},
    };
    const int ne = (int)(sizeof EV / sizeof EV[0]);
    int t = 0, e = 0;
    sub_init(s);
    while (t < total) {
        int n = blk ? blk : 1 + (int)(rnd() % 256);
        while (e < ne && EV[e].at <= t) {
            if (EV[e].what == 1)
                sub_note_on(s, EV[e].a, EV[e].b, EV[e].c);
            else if (EV[e].what == 2)
                sub_note_off(s);
            else
                sub_set(s, EV[e].a, EV[e].b);
            e++;
        }
        if (e < ne && n > EV[e].at - t)
            n = EV[e].at - t;                       /* a block ends where the next event falls */
        if (n > total - t)
            n = total - t;
        sub_render(s, out + t, n);
        t += n;
    }
}

static void test_blocks(void)
{
    static sub_t s;
    static const int BLK[] = {1, 37, 64, 0};
    int i, k, diff;
    run_events(&s, ref, 40000, 256);
    for (k = 0; k < (int)(sizeof BLK / sizeof BLK[0]); k++) {
        run_events(&s, buf, 40000, BLK[k]);
        for (i = 0, diff = -1; i < 40000 && diff < 0; i++)
            if (memcmp(&ref[i], &buf[i], sizeof ref[i]))
                diff = i;
        CHECK(diff < 0, "blocks of %d differ from 256 at sample %d", BLK[k], diff);
    }
    printf("  the same samples whatever the block sizes: checked\n");
}

static void test_knobs(void)
{
    static sub_t s;
    float peak = 0.0f;
    int i, n, bad = 0;
    sub_init(&s);
    rng = 99u;
    for (n = 0; n < 4000; n++) {                     /* every knob anywhere, any note, held or not */
        int p = (int)(rnd() % SUB_NPARAMS), len = 1 + (int)(rnd() % 256);
        sub_set(&s, p, (int)(rnd() % 128u));
        if (!(rnd() % 3))
            sub_note_on(&s, (int)(rnd() % 128), rnd() & 1, rnd() & 1);
        else if (!(rnd() % 5))
            sub_note_off(&s);
        sub_render(&s, buf, len);
        for (i = 0; i < len; i++) {
            bad += !isfinite(buf[i]);
            peak = fabsf(buf[i]) > peak ? fabsf(buf[i]) : peak;
        }
    }
    CHECK(!bad && peak < 8.0f, "any setting: %d not finite, peak %.2f", bad, peak);
    printf("  every knob anywhere: peak %.2f\n", peak);
}

int main(void)
{
    test_params();
    test_reese();
    test_glide();
    test_drive();
    test_release();
    test_blocks();
    test_knobs();
    printf(fails ? "sub_test: %d FAILED\n" : "sub_test: ok\n", fails);
    return fails ? 1 : 0;
}
