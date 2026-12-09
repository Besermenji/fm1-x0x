/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X FM: a 2-operator FM voice, the STAB's and the PAD's second engine (engine.h SYN_TAG_FM0..).
 *
 * A step's note is the root of a chord (SHAPE, as the chord voice's), and each chord note is one operator
 * pair: a sine modulator with self-feedback into a sine carrier.
 *   pitch     carrier = note x CAR; modulator = note x MOD x FINE. CAR:MOD need not be whole: bells, clangs
 *   feedback  DX7-style: the mean of the modulator's last two outputs, x FDBK (high feedback stays a buzz,
 *             not noise)
 *   index     INDEX + IENV x an envelope that starts at 1 on each new note and decays with IDECAY
 *   aliasing  per note, when it is tuned: the index is held under Carson's 10 kHz (max(0, 10 kHz / f_mod - 1)),
 *             feedback thins out above 2 kHz, and a carrier past 0.45 of the rate is left out
 *   amp       the chord voice's ADSR and gain glide. An accent is 1.35x louder and IEnv +2 (a brighter hit)
 *   DRIFT     a slow triangle on the index (the PAD's LFO rates, 0 = off)
 * No filter and no drive: the index envelope is its brightness.
 *
 * Notes follow the 303's rules: a tie holds, a note after a sliding step glides every pair without
 * retriggering. Mono and self-contained (no mutable static state). Everything that moves does so per sample
 * or on a fixed FM_CTRL grid of its own, so a render's output does not depend on its block sizes. */
#pragma once
#include <stdint.h>
#include "x0x_param.h"
#include "x0x_dsp.h"

#define FM_VOICES 4                      /* the most notes a chord has (stab.h STAB_VOICES) */
#define FM_CTRL 8                        /* samples between DRIFT's updates */

/* parameter indices (T_SYN slots 0-14; 15 is the engine tag). 4-10 mean what they do on the chord voice */
enum {
    FM_MOD, FM_FINE, FM_INDEX, FM_FDBK,          /* TONE */
    FM_SHAPE, FM_ATTACK, FM_DECAY, FM_VOLUME,    /* CHORD */
    FM_SUSTAIN, FM_RELEASE, FM_DETUNE, FM_IENV,  /* ENV */
    FM_IDECAY, FM_CAR, FM_DRIFT,                 /* MOD (and the ENGINE row on knob 4) */
    FM_NPARAMS
};
enum { FM_BELL, FM_CLANG, FM_PAD, FM_SCREECH, FM_NSTARTS };   /* the factory starts */
enum { FM_ENV_ATTACK, FM_ENV_DECAY, FM_ENV_RELEASE };

typedef struct fm {
    uint8_t pot[FM_NPARAMS];

    /* derived from the pots (fm_set) */
    float mr, cr;                        /* the modulator's (with FINE) and the carrier's ratio to the note */
    float index, iamt, fbk;              /* turns of phase: INDEX, IENV, FDBK */
    float idec_c, dec_c, rel_c, att_inc; /* per-sample multipliers, the attack's rise a sample */
    float sustain, vol_g, detune;        /* detune: cents between the outer notes and the root */
    float drift;                         /* DRIFT's depth: the index's swing either way, a share of it */

    /* the chord */
    int root, nv;
    float g[FM_VOICES], g_to[FM_VOICES]; /* each note's pitch, turns a sample, gliding toward g_to */
    float pc[FM_VOICES], pm[FM_VOICES];  /* the carriers' and modulators' phases, turns */
    float m1[FM_VOICES], m2[FM_VOICES];  /* the modulators' last two outputs (feedback) */
    float cap[FM_VOICES];                /* the index's ceiling for the note (Carson), turns */
    float fb[FM_VOICES];                 /* its feedback, turns, thinned out above 2 kHz */
    float kc[FM_VOICES];                 /* 1, or 0: a carrier too high to play */

    /* voice */
    int gate, idle, stage, accent;
    float amp, ienv, gain;               /* gain: VOLUME and the accent's boost, glided */
    float dmul;                          /* DRIFT's factor on the index, set on the grid */
    int ctl;                             /* samples left to the next grid point */
    uint32_t lfo, lfo_inc;               /* DRIFT's phase, 2^32 a turn, and its step a sample: it runs on in silence */
} fm_t;

typedef char fm_size_fits[(sizeof(fm_t) <= 400) ? 1 : -1];   /* #13's memory budget */

void fm_init(fm_t *s);                          /* the BELL start, silent */
void fm_start(fm_t *s, int which);              /* a factory start's pots (FM_BELL..) */
const uint8_t *fm_start_pots(int which);        /* its FM_NPARAMS pot values */
void fm_note_on(fm_t *s, int note, int accent, int slide);
void fm_note_off(fm_t *s);
void fm_render(fm_t *s, float *out, int n);
int fm_nparams(void);
const x0x_param_t *fm_param(int i);
void fm_set(fm_t *s, int i, int value);
int fm_get(const fm_t *s, int i);
