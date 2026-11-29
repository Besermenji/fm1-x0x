/* SPDX-License-Identifier: GPL-3.0-only */
/* The STAB (dsp/stab.c): each SHAPE plays its notes and no others, a released note falls silent and
 * stays silent, a slide glides without retriggering, a render does not depend on its block sizes, and
 * no setting of the knobs makes it blow up. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#define X0X_DSP_TABLES_DEFINE               /* the tables fxbus.c holds in the firmware */
#include "stab.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define SR 44100
static float buf[SR * 4];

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

/* a plain, open sound: the notes come through unfiltered and clean */
static void plain(stab_t *s, int shape)
{
    stab_init(s);
    stab_set(s, STAB_SHAPE, shape);
    stab_set(s, STAB_CUTOFF, 127);
    stab_set(s, STAB_RESO, 0);
    stab_set(s, STAB_ENVMOD, 0);
    stab_set(s, STAB_DRIVE, 0);
    stab_set(s, STAB_DETUNE, 0);
    stab_set(s, STAB_SUSTAIN, 127);
    stab_set(s, STAB_VOLUME, 127);
}

static void test_shapes(void)
{
    static const int want[STAB_NSHAPES][5] = {      /* semitones above the root, -1 ends */
        {0, 3, 7, -1}, {0, 3, 7, 10, -1}, {0, 7, 12, -1}, {0, 5, 7, -1}, {0, 1, 7, -1}};
    int sh;
    for (sh = 0; sh < STAB_NSHAPES; sh++) {
        static stab_t s;
        double lo = 1e9, hi = 0.0;
        int k, st;
        plain(&s, sh);
        stab_note_on(&s, 57, 0, 0);                 /* A3, 220 Hz */
        stab_render(&s, buf, SR + SR / 2);
        for (k = 0; k < 5 && want[sh][k] >= 0; k++)
            lo = fmin(lo, mag(buf + SR / 2, SR, 220.0 * pow(2.0, want[sh][k] / 12.0)));
        for (st = 1; st < 12; st++) {               /* the other semitones of the octave above the root */
            int in = 0;
            for (k = 0; k < 5 && want[sh][k] >= 0; k++)
                in |= want[sh][k] == st;
            if (!in)
                hi = fmax(hi, mag(buf + SR / 2, SR, 220.0 * pow(2.0, st / 12.0)));
        }
        CHECK(lo > 0.02 && lo > 20.0 * hi, "shape %s: weakest chord note %.4f, strongest other %.4f",
              stab_param(STAB_SHAPE)->names[sh], lo, hi);
    }
    printf("  shapes: each plays its notes and no others: checked\n");
}

static void test_release(void)
{
    static stab_t s;
    int i, n, idle_at = -1;
    stab_init(&s);
    stab_note_on(&s, 57, 0, 0);
    stab_render(&s, buf, SR / 5);
    CHECK(!s.idle, "sounding while held");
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
    printf("  a released note falls silent: checked\n");
}

static void test_slide(void)
{
    static stab_t s;
    float was;
    stab_init(&s);
    stab_set(&s, STAB_SUSTAIN, 90);
    stab_note_on(&s, 45, 0, 0);
    stab_render(&s, buf, 4000);
    was = s.fenv;
    stab_note_on(&s, 57, 0, 1);                     /* slid into: the envelopes run on, the pitch glides */
    CHECK(s.fenv == was && s.stage == STAB_ENV_DECAY, "a slide retriggers nothing");
    CHECK(s.inc[0] < s.inc_to[0] * 0.6f, "a slide starts at the old pitch");
    stab_render(&s, buf, SR / 2);
    CHECK(fabsf(s.inc[0] / s.inc_to[0] - 1.0f) < 1e-3f, "and arrives");
    stab_note_on(&s, 45, 0, 0);
    CHECK(s.fenv == 1.0f && s.stage == STAB_ENV_ATTACK && s.inc[0] == s.inc_to[0], "a new note retriggers, in tune");
    stab_note_off(&s);
    stab_note_on(&s, 52, 0, 1);                     /* nothing held to slide from */
    CHECK(s.fenv == 1.0f && s.inc[0] == s.inc_to[0], "a slide after a release is a new note");
    printf("  ties and slides as the 303s: checked\n");
}

/* the same events at the same samples, rendered in blocks of `blk` (0: random 1..256) */
static void run_events(stab_t *s, float *out, int total, int blk)
{
    static const struct { int at, what, a, b, c; } EV[] = {
        {0, 1, 57, 1, 0}, {3000, 3, STAB_CUTOFF, 100, 0}, {5001, 1, 60, 0, 1}, {9000, 3, STAB_SHAPE, STAB_M7, 0},
        {12003, 2, 0, 0, 0}, {14000, 1, 48, 0, 0}, {15007, 3, STAB_DETUNE, 90, 0}, {17000, 1, 55, 1, 0},
        {20000, 2, 0, 0, 0}, {30000, 1, 62, 0, 0}, {31000, 2, 0, 0, 0}};
    int t = 0, e = 0, ne = (int)(sizeof EV / sizeof EV[0]);
    stab_init(s);
    rng = 12345u;
    while (t < total) {
        int n = blk ? blk : 1 + (int)(rnd() % 256);
        while (e < ne && EV[e].at <= t) {
            if (EV[e].what == 1)
                stab_note_on(s, EV[e].a, EV[e].b, EV[e].c);
            else if (EV[e].what == 2)
                stab_note_off(s);
            else
                stab_set(s, EV[e].a, EV[e].b);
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
    static float a[40000], b[40000];
    static const int BLK[] = {1, 7, 64, 0};
    int i, k, diff;
    run_events(&s, a, 40000, 256);
    for (k = 0; k < (int)(sizeof BLK / sizeof BLK[0]); k++) {
        run_events(&s, b, 40000, BLK[k]);
        for (i = 0, diff = -1; i < 40000 && diff < 0; i++)
            if (memcmp(&a[i], &b[i], sizeof a[i]))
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
    stab_init(&s);                                   /* the default stab's level */
    stab_note_on(&s, 57, 1, 0);
    stab_render(&s, buf, SR);
    for (i = 0; i < SR; i++)
        dflt = fmaxf(dflt, fabsf(buf[i]));
    CHECK(dflt > 0.1f && dflt < 1.0f, "the default stab's peak %.3f", dflt);
    stab_init(&s);
    rng = 99u;
    for (n = 0; n < 4000; n++) {                     /* every knob anywhere, any note, held or not */
        int p = (int)(rnd() % STAB_NPARAMS), len = 1 + (int)(rnd() % 256);
        stab_set(&s, p, (int)(rnd() % (stab_param(p)->max + 1u)));
        if (!(rnd() % 3))
            stab_note_on(&s, (int)(rnd() % 128), rnd() & 1, rnd() & 1);
        else if (!(rnd() % 7))
            stab_note_off(&s);
        stab_render(&s, buf, len);
        for (i = 0; i < len; i++) {
            if (!isfinite(buf[i]))
                bad++;
            peak = fmaxf(peak, fabsf(buf[i]));
        }
    }
    CHECK(!bad, "%d samples not finite", bad);
    CHECK(peak < 4.0f, "peak %.2f", peak);
    printf("  knobs anywhere: finite, peak %.2f (default stab %.2f): checked\n", peak, dflt);
}

int main(void)
{
    CHECK(sizeof(stab_t) <= 400, "stab_t %zu B", sizeof(stab_t));
    test_shapes();
    test_release();
    test_slide();
    test_blocks();
    test_knobs();
    printf("stab (%zu B): %s\n", sizeof(stab_t), fails ? "FAIL" : "ok");
    return fails != 0;
}
