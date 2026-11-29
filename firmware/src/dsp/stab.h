/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X STAB: a chord voice, built from X0X's own blocks. Part 3's, and #6's PAD reuses it.
 *
 * A step's note is the root of a chord (SHAPE), one polyBLEP saw a note, spread by DETUNE. The sum
 * goes through the 303's TeeBeeFilter (teebee.h) at the base rate, as the 303's lite path runs it,
 * with a filter envelope (ENVMOD, FDECAY) of its own, then the drive stage (x0x_dsp.h dsp_shape,
 * its diode) and an ADSR. The envelope times run from a stab's (milliseconds) to a pad's (seconds).
 *
 * Notes follow the 303's rules: a tie holds (the sequencer sends no note), a note after a sliding
 * step glides every chord note without retriggering the envelopes, and an accent is louder with a
 * deeper filter sweep.
 *
 * Mono and self-contained (no mutable static state). Everything that moves does so per sample or on
 * a fixed STAB_CTRL grid of its own, so a render's output does not depend on its block sizes. */
#pragma once
#include <stdint.h>
#include "x0x_param.h"
#include "x0x_dsp.h"

#define STAB_VOICES 4                    /* the most notes a chord has */
#define STAB_CTRL 8                      /* samples between the filter's coefficient updates */

/* parameter indices (pages of four: the UI shows KNOB 1-4) */
enum {
    STAB_CUTOFF, STAB_RESO, STAB_ENVMOD, STAB_FDECAY,        /* page 1 */
    STAB_SHAPE, STAB_ATTACK, STAB_DECAY, STAB_VOLUME,        /* page 2 */
    STAB_SUSTAIN, STAB_RELEASE, STAB_DETUNE, STAB_DRIVE,     /* page 3 */
    STAB_NPARAMS
};
enum { STAB_MIN, STAB_M7, STAB_FIFTH, STAB_SUS4, STAB_PHRYG, STAB_NSHAPES };
enum { STAB_ENV_ATTACK, STAB_ENV_DECAY, STAB_ENV_RELEASE };   /* decay settles on the sustain level */

typedef struct stab {
    uint8_t pot[STAB_NPARAMS];

    /* derived from the pots (stab_set) */
    float cutoff, reso, envmod;          /* Hz, the 303's skewed resonance, the sweep in octaves */
    float fdec_c, dec_c, rel_c;          /* per-sample multipliers */
    float att_inc;                       /* the attack's rise a sample */
    float sustain, vol_g, detune;        /* detune: cents between the outer notes and the root */
    dsp_shape_t shape;
    int drive_on;

    /* the chord */
    int root;                            /* the note being played, MIDI */
    int nv;                              /* notes in it */
    float phase[STAB_VOICES];            /* turns, 0..1; free-running while sounding */
    float inc[STAB_VOICES], inc_to[STAB_VOICES];   /* turns a sample, gliding toward inc_to */

    /* voice */
    int gate, idle, stage;               /* STAB_ENV_* */
    int accent;
    float amp, fenv;
    float gain;                          /* VOLUME and the accent's boost, glided: no step on a new note */
    float y1, y2, y3, y4, fbx, fby;      /* TeeBeeFilter */
    float shape_st[2];                   /* dsp_shape's state */
    float fb_b0, fb_a1;                  /* its feedback highpass, 150 Hz */

    /* control rate: the filter's coefficients, interpolated across each STAB_CTRL samples */
    int ctl;                             /* samples left in this one */
    int snap;                            /* the next one jumps (from idle) */
    float c_b0, c_k, c_g2, d_b0, d_k, d_g2;
} stab_t;

typedef char stab_size_fits[(sizeof(stab_t) <= 400) ? 1 : -1];   /* #4's memory budget */

void stab_init(stab_t *s);
void stab_note_on(stab_t *s, int note, int accent, int slide);
void stab_note_off(stab_t *s);
void stab_render(stab_t *s, float *out, int n);
int stab_nparams(void);
const x0x_param_t *stab_param(int i);
void stab_set(stab_t *s, int i, int value);
int stab_get(const stab_t *s, int i);
