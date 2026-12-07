/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X SUB: see sub.h. */
#include "sub.h"
#include "teebee.h"

#define SUB_SR DSP_SR
#define SUB_IDLE_AMP 1.0e-5f             /* released and below -100 dB: silent */
#define SUB_GAIN_A 0.004525f             /* 1 - exp(-1 / (5 ms * 44.1 kHz)): the gain's and REESE's moves */
#define SUB_ACCENT_OCT 1.0f              /* an accent: this much deeper a filter sweep ... */
#define SUB_ACCENT_GAIN 1.35f            /* ... and this much louder (+2.6 dB) */
#define SUB_SINE 0.5f                    /* the sine's peak into the drive */
#define SUB_SAW 0.33f                    /* each saw's, into the filter: in the C1 octave the reese as loud as the sine */
#define SUB_OUT 1.45f                    /* after it all: at the defaults, about as loud as a factory 303 */
#define SUB_FC_MIN 50.0f
#define SUB_DC_A 0.000712f               /* 1 - exp(-2 pi * 5 Hz / 44.1 kHz): the driven note's DC blocker */

static const x0x_param_t params[SUB_NPARAMS] = {
    { "Reese", 127, 0, 0 },          /* 0 the sine .. 127 the reese alone */
    { "Detune", 127, 38, 0 },        /* 0 .. 40 cents between the saws */
    { "Cutoff", 127, 72, 0 },        /* the reese's: 50 .. 4000 Hz, exponential */
    { "Reso", 127, 0, 0 },           /* 0 .. 100 %; its feedback highpass lifts the deepest notes */
    { "Attack", 127, 0, 0 },         /* 1 ms .. 2 s, to full */
    { "Decay", 127, 70, 0 },         /* 10 ms .. 8 s */
    { "Sustn", 127, 110, 0 },
    { "Rel", 127, 30, 0 },           /* 5 ms .. 8 s; short: no mud */
    { "Glide", 127, 55, 0 },         /* 10 ms .. 1 s to get there */
    { "EnvMod", 127, 24, 0 },        /* 0 .. 4 octaves */
    { "Drive", 127, 0, 0 },          /* 0 = bypass */
    { "Volume", 127, 110, 0 },       /* -60 .. 0 dB, as the 303's */
};

int sub_nparams(void) { return SUB_NPARAMS; }
const x0x_param_t *sub_param(int i) { return (i >= 0 && i < SUB_NPARAMS) ? &params[i] : 0; }
int sub_get(const sub_t *s, int i) { return sub_param(i) ? s->pot[i] : 0; }

/* the per-sample multiplier of an exponential with time constant ms */
static float tau_coeff(float ms) { return fm_expf(-1000.0f / (ms * SUB_SR)); }

/* a time pot: lo ms at 0, lo * 2^span ms at 127 */
static float pot_ms(float n, float lo, float span) { return lo * fm_exp2f(n * span); }

void sub_set(sub_t *s, int i, int v)
{
    const x0x_param_t *d = sub_param(i);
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
    case SUB_REESE:                                             /* a quarter turn; the ends exact */
        s->sine_to = v == 0 ? 1.0f : v == 127 ? 0.0f : fm_cosf(n * (0.5f * FM_PI));
        s->saw_to = v == 0 ? 0.0f : v == 127 ? 1.0f : fm_sinf(n * (0.5f * FM_PI));
        break;
    case SUB_DETUNE:
        s->up = fm_exp2f(n * (20.0f / 1200.0f));
        s->down = fm_exp2f(n * (-20.0f / 1200.0f));
        break;
    case SUB_CUTOFF:
        s->cutoff = SUB_FC_MIN * fm_exp2f(n * 6.321928095f);    /* log2(4000 / 50) */
        break;
    case SUB_RESO:                                              /* the 303's skew */
        s->reso = (1.0f - fm_expf(-3.0f * n)) * (1.0f / 0.950212932f);
        break;
    case SUB_ATTACK:
        s->att_inc = 1000.0f / (pot_ms(n, 1.0f, 10.965784285f) * SUB_SR);     /* log2(2000) */
        break;
    case SUB_DECAY:
        s->dec_c = tau_coeff(pot_ms(n, 10.0f, 9.643856190f));   /* log2(800) */
        break;
    case SUB_SUSTAIN:
        s->sustain = n;
        break;
    case SUB_RELEASE:
        s->rel_c = tau_coeff(pot_ms(n, 5.0f, 10.643856190f));   /* log2(1600) */
        break;
    case SUB_GLIDE:                                             /* three time constants: 95 % of the way */
        s->glide_c = tau_coeff(pot_ms(n, 10.0f, 6.643856190f) * (1.0f / 3.0f));   /* log2(100) */
        break;
    case SUB_ENVMOD:
        s->envmod = 4.0f * n;
        break;
    case SUB_DRIVE:
        if (v > 0 && !s->drive_on)                  /* back from bypass: not what the stage held then */
            s->shape_st[0] = s->shape_st[1] = s->dc = 0.0f;
        s->drive_on = v > 0;
        dsp_shape_prep(&s->shape, 0.6f + 5.4f * n, 0);
        break;
    case SUB_VOLUME:
        s->vol_g = v ? fm_db2lin(-60.0f + 60.0f * n) : 0.0f;
        break;
    }
}

static void clear_filter(sub_t *s)
{
    s->y1 = s->y2 = s->y3 = s->y4 = s->fbx = s->fby = 0.0f;
    s->shape_st[0] = s->shape_st[1] = 0.0f;
    s->dc = 0.0f;
}

void sub_init(sub_t *s)
{
    uint8_t *p = (uint8_t *)s;
    float x;
    unsigned k;
    int i;
    for (k = 0; k < sizeof *s; k++)
        p[k] = 0;
    x = fm_expf(-FM_TWO_PI * 150.0f / SUB_SR);
    s->fb_b0 = 0.5f * (1.0f + x);
    s->fb_a1 = x;
    for (i = 0; i < SUB_NPARAMS; i++)
        sub_set(s, i, params[i].def);
    s->ph_up = 0.5f;                       /* a quarter turn apart: no cancelling at DETUNE 0 */
    s->ph_down = 0.75f;
    s->idle = 1;
}

void sub_note_on(sub_t *s, int note, int accent, int slide)
{
    const int nt = note < 0 ? 0 : note > 127 ? 127 : note;
    const float inc = 440.0f * fm_exp2f((float)(nt - 69) * (1.0f / 12.0f)) * (1.0f / SUB_SR);
    slide = slide && s->gate;                       /* a slide needs a note held to slide from */
    s->off = slide ? s->inc + s->off - inc : 0.0f;  /* from where the pitch is, or there at once */
    s->inc = inc;
    s->accent = accent != 0;
    if (!slide) {                                   /* a new note: envelopes from the top */
        s->stage = SUB_ENV_ATTACK;                  /* (from where the amp is: no click) */
        s->fenv = 1.0f;
        s->ctl = 0;
    }
    if (s->idle) {
        s->idle = 0;
        s->ctl = 0;
        s->snap = 1;
        s->ph = 0.0f;
        s->gain = s->vol_g * (s->accent ? SUB_ACCENT_GAIN : 1.0f);   /* from silence: nothing to glide */
        s->sine_g = s->sine_to;
        s->saw_g = s->saw_to;
    }
    s->gate = 1;
}

void sub_note_off(sub_t *s)
{
    if (s->gate) {
        s->gate = 0;
        s->stage = SUB_ENV_RELEASE;
    }
}

void sub_render(sub_t *s, float *out, int n)
{
    int i = 0;

    if (!s->idle) {
        const float gain_to = s->vol_g * (s->accent ? SUB_ACCENT_GAIN : 1.0f);
        const float depth = s->envmod + (s->accent ? SUB_ACCENT_OCT : 0.0f);
        const float fb_b0 = s->fb_b0, fb_a1 = s->fb_a1;
        float y1 = s->y1, y2 = s->y2, y3 = s->y3, y4 = s->y4, fbx = s->fbx, fby = s->fby;
        float f_b0 = s->c_b0, k = s->c_k, g2 = s->c_g2;
        float amp = s->amp, fenv = s->fenv, gain = s->gain, off = s->off;
        float sine_g = s->sine_g, saw_g = s->saw_g;
        float ph = s->ph, pu = s->ph_up, pd = s->ph_down;
        int stage = s->stage, ctl = s->ctl;

        for (; i < n; i++) {
            float inc, y;
            if (!ctl) {                            /* a new set of filter coefficients */
                float fc, fx, t_b0, t_k, t_g2;
                fc = fm_clampf(s->cutoff * fm_exp2f(depth * fenv), SUB_FC_MIN, 16000.0f);
                TB_COEFFS(fc, SUB_SR, s->reso, fx, t_b0, t_k, t_g2);
                if (s->snap) {
                    f_b0 = t_b0, k = t_k, g2 = t_g2;
                    s->d_b0 = s->d_k = s->d_g2 = 0.0f;
                    s->snap = 0;
                } else {
                    s->d_b0 = (t_b0 - f_b0) * (1.0f / (float)SUB_CTRL);
                    s->d_k = (t_k - k) * (1.0f / (float)SUB_CTRL);
                    s->d_g2 = (t_g2 - g2) * (1.0f / (float)SUB_CTRL);
                }
                fenv = fm_flush(fenv);             /* (a held note's runs down to nothing) */
                amp = fm_flush(amp);
                off = fm_flush(off);
                sine_g = fm_flush(sine_g);
                saw_g = fm_flush(saw_g);
                if (s->saw_to == 0.0f && saw_g == 0.0f)     /* the saws rest: they come back to a clean filter */
                    y1 = y2 = y3 = y4 = fbx = fby = 0.0f;
                ctl = SUB_CTRL;
            }
            ctl--;

            if (stage == SUB_ENV_ATTACK) {
                amp += s->att_inc;
                if (amp >= 1.0f) {
                    amp = 1.0f;
                    stage = SUB_ENV_DECAY;
                }
            } else if (stage == SUB_ENV_DECAY) {
                amp = s->sustain + (amp - s->sustain) * s->dec_c;
            } else {
                amp *= s->rel_c;
            }
            fenv *= s->dec_c;

            inc = s->inc + off;
            off *= s->glide_c;
            f_b0 += s->d_b0;
            k += s->d_k;
            g2 += s->d_g2;
            y = 0.0f;
            if (s->saw_to != 0.0f || saw_g != 0.0f) {   /* (the sine alone costs no saws and no ladder) */
                const float iu = inc * s->up, id = inc * s->down;
                const float x = (pu + pu - 1.0f - blep(pu, iu) + pd + pd - 1.0f - blep(pd, id)) * SUB_SAW;
                pu += iu;
                if (pu >= 1.0f)
                    pu -= 1.0f;
                pd += id;
                if (pd >= 1.0f)
                    pd -= 1.0f;
                TB_LADDER_STEP(x, y);
            }

            sine_g += (s->sine_to - sine_g) * SUB_GAIN_A;
            saw_g += (s->saw_to - saw_g) * SUB_GAIN_A;
            y = y * saw_g + fm_sin_turns(ph) * (SUB_SINE * sine_g);
            ph += inc;
            if (ph >= 1.0f)
                ph -= 1.0f;

            if (s->drive_on) {                     /* a filtered saw is lopsided: clipped, it has DC */
                y = dsp_shape(&s->shape, y, s->shape_st) - s->dc;
                s->dc += y * SUB_DC_A;
            }
            gain += (gain_to - gain) * SUB_GAIN_A;
            out[i] = y * amp * gain * SUB_OUT;

            if (stage == SUB_ENV_RELEASE && amp < SUB_IDLE_AMP) {
                s->idle = 1;
                amp = 0.0f;
                i++;
                break;
            }
        }
        s->y1 = y1, s->y2 = y2, s->y3 = y3, s->y4 = y4, s->fbx = fbx, s->fby = fby;
        s->c_b0 = f_b0, s->c_k = k, s->c_g2 = g2;
        s->amp = amp, s->fenv = fenv, s->gain = gain, s->off = off;
        s->sine_g = sine_g, s->saw_g = saw_g;
        s->ph = ph, s->ph_up = pu, s->ph_down = pd;
        s->stage = stage, s->ctl = ctl;
        if (s->idle)
            clear_filter(s);                       /* the next note starts from a clean filter */
    }
    for (; i < n; i++)
        out[i] = 0.0f;
}
