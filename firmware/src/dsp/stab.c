/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X STAB: see stab.h. */
#include "stab.h"
#include "teebee.h"

#define STAB_SR DSP_SR
#define STAB_IDLE_AMP 1.0e-5f            /* released and below -100 dB: silent */
#define STAB_GLIDE_A 0.000907f           /* 1 - exp(-1 / (25 ms * 44.1 kHz)): a slide's pitch */
#define STAB_GAIN_A 0.004525f            /* 1 - exp(-1 / (5 ms * 44.1 kHz)): the gain's moves */
#define STAB_ACCENT_OCT 1.0f             /* an accent: this much deeper a filter sweep ... */
#define STAB_ACCENT_GAIN 1.35f           /* ... and this much louder (+2.6 dB) */
#define STAB_LEVEL 0.55f                 /* the chord's sum, scaled by 1 / sqrt(notes), into the filter */
#define STAB_OUT 2.0f                    /* +6 dB after it: at the defaults, about as loud as a factory 303 */
#define PAD_DRIFT_OCT 2.0f               /* DRIFT at 127: the cutoff this far either way ... */
#define PAD_DRIFT_HZ 0.05f               /* ... and the LFO from here (0) to ten times it (127) */
#define PAD_NOISE_LEVEL 1.0f             /* the noise's peak into the filter, which takes most of white noise away */
#define PAD_FC_MIN 50.0f                 /* its filter's floor (the STAB's is 200 Hz): room for DRIFT and RISE */
#define PAD_RISE_OCT 4.0f                /* a riser's cutoff starts this far below the knob */
#define PAD_RISEN 0xFFFFFFFFu
#define PAD_RISE_K (4294967296.0f / (240.0f * STAB_SR))   /* a bar's step a sample at 1 BPM: 240 s a bar */

static const char *const shape_names[STAB_NSHAPES] = { "Min", "m7", "5th", "Sus4", "Phryg" };

/* each shape's notes above the root, semitones; Phryg is the Phrygian b2 */
static const int8_t shape_iv[STAB_NSHAPES][STAB_VOICES] = {
    { 0, 3, 7, 0 }, { 0, 3, 7, 10 }, { 0, 7, 12, 0 }, { 0, 5, 7, 0 }, { 0, 1, 7, 0 },
};
static const uint8_t shape_n[STAB_NSHAPES] = { 3, 4, 3, 3, 3 };
static const float norm_of[STAB_VOICES + 1] = { 0.0f, 1.0f, 0.70710678f, 0.57735027f, 0.5f };   /* 1 / sqrt(n) */
/* DETUNE spreads the notes off the root's pitch, in these shares of it */
static const float spread[STAB_VOICES] = { 0.0f, 1.0f, -1.0f, 0.5f };

static const x0x_param_t params[STAB_NPARAMS] = {
    { "Cutoff", 127, 64, 0 },        /* 200 .. 8000 Hz, exponential */
    { "Reso", 127, 45, 0 },          /* 0 .. 100 % */
    { "EnvMod", 127, 64, 0 },        /* 0 .. 5 octaves */
    { "FDecay", 127, 45, 0 },        /* the filter's: 20 ms .. 8 s */
    { "Shape", STAB_NSHAPES - 1, STAB_M7, shape_names },
    { "Attack", 127, 0, 0 },         /* 1 ms .. 4 s, to full */
    { "Decay", 127, 55, 0 },         /* 10 ms .. 8 s */
    { "Volume", 127, 110, 0 },       /* -60 .. 0 dB, as the 303's; 110 = the factory 303s' */
    { "Sustn", 127, 0, 0 },          /* 0: a stab; a pad holds */
    { "Rel", 127, 40, 0 },           /* 5 ms .. 8 s */
    { "Detune", 127, 30, 0 },        /* 0 .. 20 cents */
    { "Drive", 127, 25, 0 },         /* 0 = bypass */
};

static const char *const rise_names[] = { "Off", "1", "2", "4", "8", "16" };   /* bars */
static const float rise_k_of[] = { 0.0f, PAD_RISE_K, PAD_RISE_K / 2.0f, PAD_RISE_K / 4.0f, PAD_RISE_K / 8.0f,
                                   PAD_RISE_K / 16.0f };

/* the PAD's: the STAB's names, a pad's values, then its own three */
static const x0x_param_t pad_params[PAD_NPARAMS] = {
    { "Cutoff", 127, 52, 0 },
    { "Reso", 127, 30, 0 },
    { "EnvMod", 127, 16, 0 },
    { "FDecay", 127, 90, 0 },
    { "Shape", STAB_NSHAPES - 1, STAB_M7, shape_names },
    { "Attack", 127, 106, 0 },       /* about 1 s */
    { "Decay", 127, 80, 0 },
    { "Volume", 127, 110, 0 },
    { "Sustn", 127, 127, 0 },
    { "Rel", 127, 80, 0 },           /* about 3.5 s to -60 dB */
    { "Detune", 127, 60, 0 },
    { "Drive", 127, 0, 0 },
    { "Drift", 127, 40, 0 },         /* 0 = off */
    { "Noise", 127, 0, 0 },          /* 0 the chord .. 127 noise alone */
    { "Rise", 5, 0, rise_names },
};

int stab_nparams(void) { return STAB_NPARAMS; }
const x0x_param_t *stab_param(int i) { return (i >= 0 && i < STAB_NPARAMS) ? &params[i] : 0; }
int pad_nparams(void) { return PAD_NPARAMS; }
const x0x_param_t *pad_param(int i) { return (i >= 0 && i < PAD_NPARAMS) ? &pad_params[i] : 0; }
static const x0x_param_t *param_of(const stab_t *s, int i) { return s->kind == STAB_KIND_PAD ? pad_param(i) : stab_param(i); }
int stab_get(const stab_t *s, int i) { return param_of(s, i) ? s->pot[i] : 0; }
void stab_set_bpm(stab_t *s, float bpm) { s->bpm = fm_clampf(bpm, 20.0f, 300.0f); }

/* the per-sample multiplier of an exponential with time constant ms */
static float tau_coeff(float ms) { return fm_expf(-1000.0f / (ms * STAB_SR)); }

/* a time pot: lo ms at 0, lo * 2^span ms at 127 */
static float pot_ms(float n, float lo, float span) { return lo * fm_exp2f(n * span); }

/* the chord's pitches for the root and SHAPE: where each note glides to */
static void tune(stab_t *s)
{
    const int sh = s->pot[STAB_SHAPE], nv = shape_n[sh];
    const float f = 440.0f * fm_exp2f((float)(s->root - 69) * (1.0f / 12.0f));
    int j;
    for (j = 0; j < STAB_VOICES; j++) {
        const float semis = (float)shape_iv[sh][j] + s->detune * spread[j] * 0.01f;
        s->inc_to[j] = f * fm_exp2f(semis * (1.0f / 12.0f)) * (1.0f / STAB_SR);
        if (j >= s->nv)
            s->inc[j] = s->inc_to[j];            /* a note the chord gains starts in tune */
    }
    s->nv = nv;
}

void stab_set(stab_t *s, int i, int v)
{
    const x0x_param_t *d = param_of(s, i);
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
    case STAB_CUTOFF:
        s->cutoff = 200.0f * fm_exp2f(n * 5.321928095f);        /* log2(8000 / 200) */
        break;
    case STAB_RESO:                                             /* the 303's skew */
        s->reso = (1.0f - fm_expf(-3.0f * n)) * (1.0f / 0.950212932f);
        break;
    case STAB_ENVMOD:
        s->envmod = 5.0f * n;
        break;
    case STAB_FDECAY:
        s->fdec_c = tau_coeff(pot_ms(n, 20.0f, 8.643856190f));  /* log2(400) */
        break;
    case STAB_SHAPE:
        tune(s);
        break;
    case STAB_ATTACK:
        s->att_inc = 1000.0f / (pot_ms(n, 1.0f, 11.965784285f) * STAB_SR);    /* log2(4000) */
        break;
    case STAB_DECAY:
        s->dec_c = tau_coeff(pot_ms(n, 10.0f, 9.643856190f));   /* log2(800) */
        break;
    case STAB_VOLUME:
        s->vol_g = v ? fm_db2lin(-60.0f + 60.0f * n) : 0.0f;
        break;
    case STAB_SUSTAIN:
        s->sustain = n;
        break;
    case STAB_RELEASE:
        s->rel_c = tau_coeff(pot_ms(n, 5.0f, 10.643856190f));   /* log2(1600) */
        break;
    case STAB_DETUNE:
        s->detune = 20.0f * n;
        tune(s);
        break;
    case STAB_DRIVE:
        s->drive_on = v > 0;
        dsp_shape_prep(&s->shape, 0.6f + 5.4f * n, 0);
        break;
    case PAD_DRIFT:
        s->drift = PAD_DRIFT_OCT * n;
        s->lfo_inc = (uint32_t)(int32_t)(PAD_DRIFT_HZ * fm_exp2f(n * 3.321928095f) * DSP_PHASE_PER_HZ);  /* log2(10) */
        break;
    case PAD_NOISE:
        s->noise = n;
        break;
    case PAD_RISE:
        s->rise_k = rise_k_of[v];
        if (!v)
            s->rise = PAD_RISEN;                    /* Off ends a rise: turned on again, it waits for a new note */
        break;
    }
}

static void clear_filter(stab_t *s)
{
    s->y1 = s->y2 = s->y3 = s->y4 = s->fbx = s->fby = 0.0f;
    s->shape_st[0] = s->shape_st[1] = 0.0f;
}

static void init(stab_t *s, int kind)
{
    static const float start[STAB_VOICES] = { 0.0f, 0.37f, 0.71f, 0.13f };   /* apart: no pile-up */
    uint8_t *p = (uint8_t *)s;
    float x;
    unsigned k;
    int i;
    for (k = 0; k < sizeof *s; k++)
        p[k] = 0;
    x = fm_expf(-FM_TWO_PI * 150.0f / STAB_SR);
    s->fb_b0 = 0.5f * (1.0f + x);
    s->fb_a1 = x;
    s->root = 57;
    s->nv = STAB_VOICES;                   /* (tune() below then glides none of them from 0) */
    s->kind = (uint8_t)kind;
    s->rng = 0x2545F491u;
    s->lfo = 0xC0000000u;                  /* three quarters round: the triangle at 0, rising */
    s->rise = PAD_RISEN;
    s->bpm = 120.0f;
    for (i = 0; param_of(s, i); i++)
        stab_set(s, i, param_of(s, i)->def);
    for (i = 0; i < STAB_VOICES; i++) {
        s->phase[i] = start[i];
        s->inc[i] = s->inc_to[i];
    }
    s->idle = 1;
}

void stab_init(stab_t *s) { init(s, STAB_KIND_STAB); }
void stab_init_pad(stab_t *s) { init(s, STAB_KIND_PAD); }

void stab_note_on(stab_t *s, int note, int accent, int slide)
{
    int j;
    slide = slide && s->gate;                       /* a slide needs a note held to slide from */
    s->root = note < 0 ? 0 : note > 127 ? 127 : note;
    tune(s);
    s->accent = accent != 0;
    if (!slide) {                                   /* a new stab: in tune at once, envelopes from the top */
        for (j = 0; j < STAB_VOICES; j++)
            s->inc[j] = s->inc_to[j];
        s->stage = STAB_ENV_ATTACK;                 /* (from where the amp is: no click) */
        s->fenv = 1.0f;
        s->ctl = 0;
        s->rise = s->rise_k > 0.0f ? 0u : PAD_RISEN;
    }
    if (s->idle) {
        s->idle = 0;
        s->ctl = 0;
        s->snap = 1;
        s->gain = s->vol_g * (s->accent ? STAB_ACCENT_GAIN : 1.0f);   /* from silence: nothing to glide */
        if (s->rise_k > 0.0f)
            s->gain = 0.0f;                         /* (a riser's gain starts at 0) */
        s->noise_at = s->noise;
    }
    s->gate = 1;
}

void stab_note_off(stab_t *s)
{
    if (s->gate) {
        s->gate = 0;
        s->stage = STAB_ENV_RELEASE;
    }
}

void stab_render(stab_t *s, float *out, int n)
{
    const int pad = s->kind == STAB_KIND_PAD;
    int i = 0, j;

    if (!s->idle) {
        const int nv = s->nv;
        const float norm = STAB_LEVEL * norm_of[nv];
        const float gain_to = s->vol_g * (s->accent ? STAB_ACCENT_GAIN : 1.0f);
        float gain = s->gain;
        const float depth = s->envmod + (s->accent ? STAB_ACCENT_OCT : 0.0f);
        const float fb_b0 = s->fb_b0, fb_a1 = s->fb_a1;
        float y1 = s->y1, y2 = s->y2, y3 = s->y3, y4 = s->y4, fbx = s->fbx, fby = s->fby;
        float f_b0 = s->c_b0, k = s->c_k, g2 = s->c_g2;
        float amp = s->amp, fenv = s->fenv;
        int stage = s->stage, ctl = s->ctl;
        /* the PAD's: the noise crossfade, and RISE's step a sample at this tempo (0: Off, or a STAB) */
        float noise_at = s->noise_at;
        const uint32_t rise_inc = (uint32_t)(int32_t)(s->bpm * s->rise_k);
        uint32_t rise = s->rise, rng = s->rng;
        float r = 1.0f;                        /* how far the riser has come, 0..1 */

        for (; i < n; i++) {
            float x = 0.0f, y, to = gain_to;
            if (rise_inc) {
                r = (float)(int32_t)(rise >> 1) * (1.0f / 2147483648.0f);
                to *= r * r;
                rise = rise_inc < PAD_RISEN - rise ? rise + rise_inc : PAD_RISEN;
            }
            if (!ctl) {                            /* a new set of filter coefficients */
                float fc, fx, t_b0, t_k, t_g2, oct = depth * fenv;
                if (pad) {                         /* DRIFT's triangle here, and the riser's climb */
                    const uint32_t ph = s->lfo + (uint32_t)i * s->lfo_inc;
                    const float t = (float)(int32_t)(ph >> 1) * (1.0f / 2147483648.0f);
                    oct += s->drift * (4.0f * fm_fabsf(t - 0.5f) - 1.0f);
                    oct -= PAD_RISE_OCT * (1.0f - r);
                }
                fc = fm_clampf(s->cutoff * fm_exp2f(oct), pad ? PAD_FC_MIN : 200.0f, 16000.0f);
                TB_COEFFS(fc, STAB_SR, s->reso, fx, t_b0, t_k, t_g2);
                if (s->snap) {
                    f_b0 = t_b0, k = t_k, g2 = t_g2;
                    s->d_b0 = s->d_k = s->d_g2 = 0.0f;
                    s->snap = 0;
                } else {
                    s->d_b0 = (t_b0 - f_b0) * (1.0f / (float)STAB_CTRL);
                    s->d_k = (t_k - k) * (1.0f / (float)STAB_CTRL);
                    s->d_g2 = (t_g2 - g2) * (1.0f / (float)STAB_CTRL);
                }
                fenv = fm_flush(fenv);             /* (a held pad's runs down to nothing) */
                amp = fm_flush(amp);
                noise_at = fm_flush(noise_at);
                ctl = STAB_CTRL;
            }
            ctl--;

            if (stage == STAB_ENV_ATTACK) {
                amp += s->att_inc;
                if (amp >= 1.0f) {
                    amp = 1.0f;
                    stage = STAB_ENV_DECAY;
                }
            } else if (stage == STAB_ENV_DECAY) {
                amp = s->sustain + (amp - s->sustain) * s->dec_c;
            } else {
                amp *= s->rel_c;
            }
            fenv *= s->fdec_c;

            for (j = 0; j < nv; j++) {             /* the saws: rising -1..1, the edge at phase 0 */
                const float inc = s->inc[j];
                float p = s->phase[j];
                x += p + p - 1.0f - blep(p, inc);
                p += inc;
                if (p >= 1.0f)
                    p -= 1.0f;
                s->phase[j] = p;
                s->inc[j] = inc + (s->inc_to[j] - inc) * STAB_GLIDE_A;
            }
            x *= norm;
            if (pad) {                             /* NOISE: white, crossfaded with the chord */
                rng ^= rng << 13;
                rng ^= rng >> 17;
                rng ^= rng << 5;
                noise_at += (s->noise - noise_at) * STAB_GAIN_A;
                x = x * (1.0f - noise_at) + (float)(int32_t)rng * (noise_at * (PAD_NOISE_LEVEL / 2147483648.0f));
            }

            f_b0 += s->d_b0;
            k += s->d_k;
            g2 += s->d_g2;
            TB_LADDER_STEP(x, y);

            if (s->drive_on)
                y = dsp_shape(&s->shape, y, s->shape_st);
            gain += (to - gain) * STAB_GAIN_A;
            out[i] = y * amp * gain * STAB_OUT;

            if (stage == STAB_ENV_RELEASE && amp < STAB_IDLE_AMP) {
                s->idle = 1;
                amp = 0.0f;
                i++;
                break;
            }
        }
        s->y1 = y1, s->y2 = y2, s->y3 = y3, s->y4 = y4, s->fbx = fbx, s->fby = fby;
        s->c_b0 = f_b0, s->c_k = k, s->c_g2 = g2;
        s->amp = amp, s->fenv = fenv, s->gain = gain;
        s->stage = stage, s->ctl = ctl;
        s->rise = rise, s->rng = rng, s->noise_at = noise_at;
        if (s->idle)
            clear_filter(s);                       /* the next note starts from a clean filter */
    }
    s->lfo += (uint32_t)n * s->lfo_inc;            /* (silent or not) */
    for (; i < n; i++)
        out[i] = 0.0f;
}
