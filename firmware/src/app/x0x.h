/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X app: the project (everything that is saved) and the app-level entry points.
 * Included by the unity build after gfx.c, so drawing helpers are in scope. */
#pragma once
#include <stdint.h>
#include "plat.h"
#include "engine.h"
#include "../seq/pattern.h"
#include "../seq/sequencer.h"
#include "../seq/tb3po.h"
#include "../seq/motion.h"
#include "../dsp/fxbus.h"            /* FX_* param indices (the send pages) */

#ifndef X0X_VERSION                     /* a release build passes its own (tools/build.py --release) */
#define X0X_VERSION "DEV"
#endif
#define PROJ_MAGIC 0x50305832u           /* "2X0P" */
#define SET_FORMAT 1u                    /* the settings' object: stays 1 (a new setting takes a reserved byte) */
#define DATA_FORMAT 2u                   /* the sound's and the stream's objects: raised when their layout changes */

typedef struct {
    uint32_t magic, format;
    uint8_t palette, keyled, clk_out, notes_out;   /* keyled: 0 off, 1 keys and the buttons' glow, 2 keys only */
    uint16_t bpm_x10;
    uint8_t keysound;                    /* a held 303 step sounds: 0 = only when stopped or recording, 1 = always */
    uint8_t autosave_off;                /* 0: save by itself while stopped and idle (ui.c autosave) */
    uint8_t midi_ch[5];                  /* each part's MIDI channel (in and out): 0 = its default, 1-16,
                                          * 17 = OFF; one a part */
    uint8_t out_loud;                    /* 1: the output 6 dB hotter (the codec's full scale) */
    uint8_t usb_full;                    /* 1: USB audio at full level, the MASTER knob for the FM-1's own outputs */
    uint8_t one_core;                    /* 1: the second core stays off (GLO > 2ND CORE, or after it crashed
                                          * beside it); applies at the next power-on */
    uint8_t cc_out;                      /* CC OUT: 0 OFF, 1 KNOBS, 2 ALL (CC_OUT_*) */
    uint8_t mix_ch;                      /* MIX MIDI CH: 0 = its default (1), 1-16, 17 = OFF */
    uint8_t pc_ch;                       /* PC IN CH: 0 = OFF, 1-16 (the Program Changes followed through
                                          * the PC MAP) */
    uint8_t rsv[37];                     /* reserved, 0. A new setting takes the first of these, and its 0 means
                                          * its default: a saved project loads only if sizeof(settings_t) stays */
} settings_t;
typedef char settings_size[(sizeof(settings_t) == 64) ? 1 : -1];
typedef char midi_ch_fits[(NPARTS <= 5) ? 1 : -1];     /* midi_ch[5] */

/* the song and the motion lanes: one blob, split across OBJ_SONG and OBJ_MOTION */
typedef struct {
    song_t song;
    lane_t lane[NLANE];
} arrange_t;

#define NPC 128                          /* Program Change numbers 0-127 */
typedef struct {
    settings_t set;
    sound_t sound;
    pattern_t pat[NPAT];
    arrange_t arr;
    uint8_t pc_map[NPC];                 /* PC MAP: what PC n plays, 0 = nothing ("-"), 1-32 = that pattern. Saved
                                          * after the packed stream, outside it, with its own CRC (project.c) */
} project_t;

extern project_t proj;

void project_defaults(void);
int project_load(void);                  /* 0 = all of it loaded; else what did not load is at its defaults */
int project_save(void);                  /* 0 = saved and verified; -7 = too much to fit (nothing written) */
int project_save_settings(void);         /* the settings alone (proj.set as it is): 0 = saved */
void project_apply_io(void);             /* the settings into the sequencer and the engine: MIDI, the output */
void project_apply_cc(void);             /* CC OUT and MIX MIDI CH into the engine */
void project_apply_pc(void);             /* PC IN CH and the PC map into the engine */
int project_mem_pct(void);
void project_flash_changed(void);        /* a restore wrote the flash: the next save writes every object */               /* how full the room for patterns, song and motion is, % */

void ui_init(void);
void ui_frame(void);
void ui_input_only(void);
int ui_dirty(void);
void ui_say(const char *a, const char *b);
void ui_warn(const char *a, const char *b);   /* ui_say for what did not happen: a screen reader says it whole */
/* backup and restore over USB (backup.c) */
void ui_flush(void);                     /* stopped: the unsaved changes saved now (a backup takes the flash's) */
void ui_hold_saves(int on);              /* 1: no save until 0 (a backup streams the flash) */
void ui_redraw(void);                    /* the whole screen drawn again at the next frame */
void app_restored(void);                 /* a restore wrote the project: loaded again, as at power-on */
