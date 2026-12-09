/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X FM: see fm.h. */
#include "fm.h"

#define FM_SR DSP_SR
#define FM_IDLE_AMP 1.0e-5f              /* released and below -100 dB: silent */
#define FM_GLIDE_A 0.000907f             /* 1 - exp(-1 / (25 ms * 44.1 kHz)): a slide's pitch (the STAB's) */
#define FM_GAIN_A 0.004525f              /* 1 - exp(-1 / (5 ms * 44.1 kHz)): the gain's moves */
#define FM_ACCENT_GAIN 1.35f             /* an accent: this much louder (+2.6 dB) ... */
#define FM_ACCENT_IENV 2.0f              /* ... and this much more IEnv (beta) */
#define FM_BETA (1.0f / FM_TWO_PI)       /* a modulation index (radians) in turns of phase */
#define FM_CARSON_HZ 10000.0f            /* (index + 1) x f_mod stays under this */
#define FM_FDBK_HZ 2000.0f               /* feedback thins out above this */
#define FM_CAR_MAX (0.45f * FM_SR)       /* a carrier above this is left out */
#define FM_OUT 0.6f                      /* the chord's sum, scaled by 1 / sqrt(notes) */
#define FM_DRIFT_DEPTH 0.75f             /* DRIFT at 127: the index this share either way ... */
#define FM_DRIFT_HZ 0.05f                /* ... and the LFO from here (0) to ten times it (127): the PAD's */

/* the chord voice's shapes (stab.c), the same names and notes */
static const char *const shape_names[] = { "Min", "m7", "5th", "Sus4", "Phryg" };
#define FM_NSHAPES 5
static const int8_t shape_iv[FM_NSHAPES][FM_VOICES] = {
    { 0, 3, 7, 0 }, { 0, 3, 7, 10 }, { 0, 7, 12, 0 }, { 0, 5, 7, 0 }, { 0, 1, 7, 0 },
};
static const uint8_t shape_n[FM_NSHAPES] = { 3, 4, 3, 3, 3 };
static const float norm_of[FM_VOICES + 1] = { 0.0f, 1.0f, 0.70710678f, 0.57735027f, 0.5f };   /* 1 / sqrt(n) */
static const float spread[FM_VOICES] = { 0.0f, 1.0f, -1.0f, 0.5f };

/* MOD: the modulator's ratio to the note. The odd ones are the inharmonic ones: sqrt 2, 1 + sqrt 2, pi, 3 sqrt 2 */
static const char *const mod_names[] = { "0.5", "1", "1.41", "1.5", "2", "2.41", "2.5", "2.76", "3", "3.14", "3.5",
                                         "4", "4.24", "5", "5.19", "6", "7", "7.13", "8", "9", "11" };
static const float mod_ratio[] = { 0.5f, 1.0f, 1.41421356f, 1.5f, 2.0f, 2.41421356f, 2.5f, 2.76f, 3.0f, 3.14159265f,
                                   3.5f, 4.0f, 4.24264069f, 5.0f, 5.19f, 6.0f, 7.0f, 7.13f, 8.0f, 9.0f, 11.0f };
#define FM_NMOD ((int)(sizeof mod_ratio / sizeof mod_ratio[0]))
static const char *const car_names[] = { "0.5", "1", "2", "3", "4" };
static const float car_ratio[] = { 0.5f, 1.0f, 2.0f, 3.0f, 4.0f };
#define FM_NCAR ((int)(sizeof car_ratio / sizeof car_ratio[0]))
typedef char fm_lists_fit[(sizeof mod_names / sizeof mod_names[0] == FM_NMOD &&
                           sizeof car_names / sizeof car_names[0] == FM_NCAR) ? 1 : -1];

/* the factory starts' pots (#13 section 4; Volume 110 in all) */
static const uint8_t starts[FM_NSTARTS][FM_NPARAMS] = {
    /* Mod Fine Idx Fdbk Shape Atk Dec Vol Sus Rel Det IEnv IDec Car Drift */
    { 10, 64, 40, 0, 2, 0, 77, 110, 0, 70, 38, 90, 70, 1, 0 },       /* BELL: 3.5, a fifth */
    { 2, 68, 78, 25, 2, 0, 42, 110, 0, 36, 0, 110, 36, 1, 0 },       /* CLANG: 1.41 */
    { 1, 67, 49, 8, 1, 106, 80, 110, 127, 80, 64, 32, 91, 1, 40 },   /* PAD: 1, m7, held */
    { 4, 64, 71, 100, 0, 0, 51, 110, 80, 40, 0, 90, 52, 1, 0 },      /* SCREECH: 2, a minor chord */
};

static const x0x_param_t params[FM_NPARAMS] = {   /* (the defaults: BELL's) */
    { "Mod", FM_NMOD - 1, 10, mod_names },
    { "Fine", 127, 64, 0 },          /* 64 = 0; -100 .. +98 cents */
    { "Index", 127, 40, 0 },         /* beta 0 .. 8, 8 n^2 */
    { "Fdbk", 127, 0, 0 },           /* 0 .. 1.5 */
    { "Shape", FM_NSHAPES - 1, 2, shape_names },
    { "Attack", 127, 0, 0 },         /* the chord voice's: 1 ms .. 4 s */
    { "Decay", 127, 77, 0 },         /* 10 ms .. 8 s */
    { "Volume", 127, 110, 0 },       /* -60 .. 0 dB */
    { "Sustn", 127, 0, 0 },
    { "Rel", 127, 70, 0 },           /* 5 ms .. 8 s */
    { "Detune", 127, 38, 0 },        /* 0 .. 20 cents */
    { "IEnv", 127, 90, 0 },          /* beta 0 .. 8, 8 n^2, on top of INDEX at a new note */
    { "IDecay", 127, 70, 0 },        /* 5 ms .. 8 s */
    { "Car", FM_NCAR - 1, 1, car_names },
    { "Drift", 127, 0, 0 },          /* 0 = off */
};

int fm_nparams(void) { return FM_NPARAMS; }
const x0x_param_t *fm_param(int i) { return (i >= 0 && i < FM_NPARAMS) ? &params[i] : 0; }
int fm_get(const fm_t *s, int i) { return fm_param(i) ? s->pot[i] : 0; }
const uint8_t *fm_start_pots(int which) { return starts[which >= 0 && which < FM_NSTARTS ? which : 0]; }

static float tau_coeff(float ms) { return fm_expf(-1000.0f / (ms * FM_SR)); }
static float pot_ms(float n, float lo, float span) { return lo * fm_exp2f(n * span); }

/* the chord's pitches for the root and SHAPE (where each note glides to), and each pair's limits there */
static void tune(fm_t *s)
{
    const int sh = s->pot[FM_SHAPE], nv = shape_n[sh];
    const float f = 440.0f * fm_exp2f((float)(s->root - 69) * (1.0f / 12.0f));
    int j;
    for (j = 0; j < FM_VOICES; j++) {
        const float semis = (float)shape_iv[sh][j] + s->detune * spread[j] * 0.01f;
        const float fj = f * fm_exp2f(semis * (1.0f / 12.0f)), fmod = fj * s->mr, fcar = fj * s->cr;
        const float k = fmod > FM_FDBK_HZ ? FM_FDBK_HZ / fmod : 1.0f;
        s->g_to[j] = fj * (1.0f / FM_SR);
        if (j >= s->nv)
            s->g[j] = s->g_to[j];                /* a note the chord gains starts in tune */
        s->cap[j] = fm_maxf(0.0f, FM_CARSON_HZ / fmod - 1.0f) * FM_BETA;
        s->fb[j] = s->fbk * k * k;
        s->kc[j] = fcar < FM_CAR_MAX ? 1.0f : 0.0f;
    }
    s->nv = nv;
}

void fm_set(fm_t *s, int i, int v)
{
    const x0x_param_t *d = fm_param(i);
    float n;
    if (!d)
        return;
    if (v < 0)
        v = 0;
    if (v > d->max)
        v = d->max;
    s->pot[i] = (uint8_t)v;
    n = (float)v * (1.0f / 127.0f);
    switch (i) {
    case FM_MOD:
    case FM_FINE:
    case FM_CAR:
        s->mr = mod_ratio[s->pot[FM_MOD]] * fm_exp2f((float)((int)s->pot[FM_FINE] - 64) * (100.0f / 64.0f / 1200.0f));
        s->cr = car_ratio[s->pot[FM_CAR]];
        tune(s);
        break;
    case FM_INDEX:
        s->index = 8.0f * n * n * FM_BETA;
        break;
    case FM_FDBK:
        s->fbk = 0.5f * 1.5f * n * FM_BETA;   /* half: the loop multiplies the two outputs' sum, not their mean */
        tune(s);
        break;
    case FM_SHAPE:
        tune(s);
        break;
    case FM_ATTACK:
        s->att_inc = 1000.0f / (pot_ms(n, 1.0f, 11.965784285f) * FM_SR);    /* log2(4000) */
        break;
    case FM_DECAY:
        s->dec_c = tau_coeff(pot_ms(n, 10.0f, 9.643856190f));   /* log2(800) */
        break;
    case FM_VOLUME:
        s->vol_g = v ? fm_db2lin(-60.0f + 60.0f * n) : 0.0f;
        break;
    case FM_SUSTAIN:
        s->sustain = n;
        break;
    case FM_RELEASE:
        s->rel_c = tau_coeff(pot_ms(n, 5.0f, 10.643856190f));   /* log2(1600) */
        break;
    case FM_DETUNE:
        s->detune = 20.0f * n;
        tune(s);
        break;
    case FM_IENV:
        s->iamt = 8.0f * n * n * FM_BETA;
        break;
    case FM_IDECAY:
        s->idec_c = tau_coeff(pot_ms(n, 5.0f, 10.643856190f));  /* log2(1600) */
        break;
    case FM_DRIFT:
        s->drift = FM_DRIFT_DEPTH * n;
        s->lfo_inc = (uint32_t)(int32_t)(FM_DRIFT_HZ * fm_exp2f(n * 3.321928095f) * DSP_PHASE_PER_HZ);  /* log2(10) */
        break;
    }
}

void fm_start(fm_t *s, int which)
{
    const uint8_t *p = fm_start_pots(which);
    int i;
    for (i = 0; i < FM_NPARAMS; i++)
        fm_set(s, i, p[i]);
}

void fm_init(fm_t *s)
{
    uint8_t *p = (uint8_t *)s;
    unsigned k;
    int j;
    for (k = 0; k < sizeof *s; k++)
        p[k] = 0;
    s->root = 57;
    s->nv = FM_VOICES;                     /* (tune() then glides none of them from 0) */
    s->mr = s->cr = 1.0f;
    s->lfo = 0xC0000000u;                  /* three quarters round: the triangle at 0, rising */
    s->dmul = 1.0f;
    fm_start(s, FM_BELL);
    for (j = 0; j < FM_VOICES; j++)
        s->g[j] = s->g_to[j];
    s->idle = 1;
}

void fm_note_on(fm_t *s, int note, int accent, int slide)
{
    int j;
    slide = slide && s->gate;                       /* a slide needs a note held to slide from */
    s->root = note < 0 ? 0 : note > 127 ? 127 : note;
    tune(s);
    s->accent = accent != 0;
    if (!slide) {                                   /* a new hit: in tune at once, envelopes from the top */
        for (j = 0; j < FM_VOICES; j++)
            s->g[j] = s->g_to[j];
        s->stage = FM_ENV_ATTACK;                   /* (from where the amp is: no click) */
        s->ienv = 1.0f;
    }
    if (s->idle) {                                  /* from silence: the operators from the top, the same hit each time */
        s->idle = 0;
        s->ctl = 0;
        for (j = 0; j < FM_VOICES; j++)
            s->pc[j] = s->pm[j] = s->m1[j] = s->m2[j] = 0.0f;
        s->gain = s->vol_g * (s->accent ? FM_ACCENT_GAIN : 1.0f);   /* nothing to glide from */
    }
    s->gate = 1;
}

void fm_note_off(fm_t *s)
{
    if (s->gate) {
        s->gate = 0;
        s->stage = FM_ENV_RELEASE;
    }
}

void fm_render(fm_t *s, float *out, int n)
{
    int i = 0, j;
    if (!s->idle) {
        const int nv = s->nv;
        const float norm = FM_OUT * norm_of[nv];
        const float gain_to = s->vol_g * (s->accent ? FM_ACCENT_GAIN : 1.0f);
        const float iamt = s->iamt + (s->accent ? FM_ACCENT_IENV * FM_BETA : 0.0f);
        const float mr = s->mr, cr = s->cr;
        float amp = s->amp, ienv = s->ienv, gain = s->gain, dmul = s->dmul;
        int stage = s->stage, ctl = s->ctl;

        for (; i < n; i++) {
            float x = 0.0f, idx;
            if (!ctl) {                            /* the grid: DRIFT's triangle on the index */
                const uint32_t ph = s->lfo + (uint32_t)i * s->lfo_inc;
                const float t = (float)(int32_t)(ph >> 1) * (1.0f / 2147483648.0f);
                dmul = 1.0f + s->drift * (4.0f * fm_fabsf(t - 0.5f) - 1.0f);
                amp = fm_flush(amp);
                ienv = fm_flush(ienv);
                ctl = FM_CTRL;
            }
            ctl--;

            if (stage == FM_ENV_ATTACK) {
                amp += s->att_inc;
                if (amp >= 1.0f) {
                    amp = 1.0f;
                    stage = FM_ENV_DECAY;
                }
            } else if (stage == FM_ENV_DECAY) {
                amp = s->sustain + (amp - s->sustain) * s->dec_c;
            } else {
                amp *= s->rel_c;
            }
            ienv *= s->idec_c;
            idx = (s->index + iamt * ienv) * dmul;

            for (j = 0; j < nv; j++) {             /* each pair: the modulator, fed back, into the carrier */
                float g = s->g[j], pm = s->pm[j], pc = s->pc[j], m;
                m = fm_sin_turns(pm + (s->m1[j] + s->m2[j]) * s->fb[j]);
                s->m2[j] = s->m1[j];
                s->m1[j] = m;
                x += fm_sin_turns(pc + fm_minf(idx, s->cap[j]) * m) * s->kc[j];
                pm += g * mr;
                pc += g * cr;
                s->pm[j] = pm - (float)(int32_t)pm;   /* (a step can pass a whole turn) */
                s->pc[j] = pc - (float)(int32_t)pc;
                s->g[j] = g + (s->g_to[j] - g) * FM_GLIDE_A;
            }
            gain += (gain_to - gain) * FM_GAIN_A;
            out[i] = x * norm * amp * gain;

            if (stage == FM_ENV_RELEASE && amp < FM_IDLE_AMP) {
                s->idle = 1;
                amp = 0.0f;
                i++;
                break;
            }
        }
        s->amp = amp, s->ienv = ienv, s->gain = gain, s->dmul = dmul;
        s->stage = stage, s->ctl = ctl;
    }
    s->lfo += (uint32_t)n * s->lfo_inc;            /* (silent or not) */
    for (; i < n; i++)
        out[i] = 0.0f;
}
