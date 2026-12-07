/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X SUB: a mono bass voice, part 4's: a sine sub and a reese, one knob between them.
 *
 * The sine is at the note. The reese is two polyBLEP saws, DETUNE apart (half up, half down), through the
 * 303's TeeBeeFilter (teebee.h) at the base rate, with its envelope (ENVMOD, as long as DECAY). REESE
 * crossfades from the one to the other at equal power; the sine skips the filter, so CUTOFF never thins
 * it. At REESE 0 the saws
 * and the filter rest. Then the drive stage (x0x_dsp.h dsp_shape, its diode, and a 5 Hz DC blocker; 0 bypasses both) and
 * an ADSR.
 *
 * Notes follow the 303's rules: a tie holds (the sequencer sends no note), a note after a sliding step
 * (or a MIDI note over a held one) glides there over GLIDE without retriggering the envelopes, and an
 * accent is louder with a deeper filter sweep. A note from silence starts the sine at its zero crossing;
 * the saws run on from where they stopped, so short notes still beat.
 *
 * Mono and self-contained (no mutable static state). Everything that moves does so per sample or on a
 * fixed SUB_CTRL grid of its own, so a render's output does not depend on its block sizes. */
#pragma once
#include <stdint.h>
#include "x0x_param.h"
#include "x0x_dsp.h"

#define SUB_CTRL 8                       /* samples between the filter's coefficient updates */

/* parameter indices (pages of four: the UI shows KNOB 1-4) */
enum {
    SUB_REESE, SUB_DETUNE, SUB_CUTOFF, SUB_RESO,             /* page 1 */
    SUB_ATTACK, SUB_DECAY, SUB_SUSTAIN, SUB_RELEASE,         /* page 2 */
    SUB_GLIDE, SUB_ENVMOD, SUB_DRIVE, SUB_VOLUME,            /* page 3 */
    SUB_NPARAMS
};
enum { SUB_ENV_ATTACK, SUB_ENV_DECAY, SUB_ENV_RELEASE };      /* decay settles on the sustain level */

typedef struct sub {
    uint8_t pot[SUB_NPARAMS];

    /* derived from the pots (sub_set) */
    float cutoff, reso, envmod;          /* Hz, the 303's skewed resonance, the sweep in octaves */
    float dec_c, rel_c, glide_c;         /* per-sample multipliers */
    float att_inc;                       /* the attack's rise a sample */
    float sustain, vol_g;
    float up, down;                      /* the saws' pitches against the note's */
    float sine_to, saw_to;               /* REESE's two gains */
    dsp_shape_t shape;
    int drive_on;

    /* the note */
    float ph, ph_up, ph_down;            /* turns, 0..1 */
    float inc, off;                      /* the note's turns a sample, and how far the glide still is from it */

    /* voice */
    int gate, idle, stage;               /* SUB_ENV_* */
    int accent;
    float amp, fenv;
    float gain;                          /* VOLUME and the accent's boost, glided: no step on a new note */
    float sine_g, saw_g;                 /* REESE as it sounds, glided: no steps */
    float y1, y2, y3, y4, fbx, fby;      /* TeeBeeFilter */
    float shape_st[2];                   /* dsp_shape's state */
    float dc;                            /* what the drive's blocker takes off */
    float fb_b0, fb_a1;                  /* its feedback highpass, 150 Hz */

    /* control rate: the filter's coefficients, interpolated across each SUB_CTRL samples */
    int ctl;                             /* samples left in this one */
    int snap;                            /* the next one jumps (from idle) */
    float c_b0, c_k, c_g2, d_b0, d_k, d_g2;
} sub_t;

typedef char sub_size_fits[(sizeof(sub_t) <= 400) ? 1 : -1];   /* #4's memory budget */

void sub_init(sub_t *s);
void sub_note_on(sub_t *s, int note, int accent, int slide);
void sub_note_off(sub_t *s);
void sub_render(sub_t *s, float *out, int n);
int sub_nparams(void);
const x0x_param_t *sub_param(int i);
void sub_set(sub_t *s, int i, int value);
int sub_get(const sub_t *s, int i);
