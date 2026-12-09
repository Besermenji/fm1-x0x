/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X audio engine; see engine.h. */
#include "engine.h"
#include "plat.h"
#include "../dsp/bass303.h"
#include "../dsp/stab.h"
#include "../dsp/fm.h"
#include "../dsp/sub.h"
#include "../dsp/fxbus.h"
#include "../dsp/master.h"
#include "../dsp/fastmath.h"

#define POOL X0X_POOL

/* time per stage of the render, in plat_cycles() units (the CPU's cycles, or the 24 MHz timer):
 * running totals (wrapping; the PERF screen takes differences) and the frames rendered. */
volatile uint32_t eng_prof[ENG_PROF_N], eng_prof_frames;
#define PROF_T(v) uint32_t v = plat_cycles()
#define PROF_ADD(k, t0) (eng_prof[k] += plat_cycles() - (t0))

/* ---------------------------------------------------------------- state --- */
seq_t seq;
volatile uint8_t eng_step[NTRACKS];
volatile uint16_t eng_peak[NPARTS];
int16_t eng_scope[SCOPE_N];
volatile uint32_t eng_scope_w;

static bass303_t b303[NBASS] POOL;
static stab_t stab POOL;                                 /* part 3's voice */
static stab_t pad POOL;                                  /* part 5's */
static sub_t subv POOL;                                  /* part 4's */
static fm_t fmv[2] POOL;                                 /* the STAB's and the PAD's FM engine (fm.h) */
/* each part's T_SYN engine tag as the ISR has it (what plays), set as slot SYN_TAG goes by (apply_param). The
 * main loop's params follow the project's own tag instead (syn_fm_main) */
static uint8_t syn_tag_isr[NPARTS];
static float syn_buf[256] POOL;                          /* the STAB's stretch (the 303s use out_l, out_r) */
static float pad_buf[256] POOL;                          /* the PAD's */
static float sub_buf[256] POOL;                          /* the SUB's */
static fxbus_t fx POOL;
static master_t mst;
#define DLY_LEN 88200
static int16_t dly_buf[DLY_LEN] POOL;
static motion_t mot;
static const sound_t *mot_base_snd;    /* the knobs' own values (the project's mirror) */
static uint8_t mot_playing;
static volatile uint8_t mot_on = 1;
static uint8_t mot_was_on = 1;
void engine_motion_enable(int on) { mot_on = (uint8_t)(on != 0); }   /* the ISR releases the knobs */
static volatile uint8_t mot_release_req;
void engine_motion_reset(void) { mot_release_req = 1; }   /* lanes changed under it (undo): knobs back */

/* overload guard: past the CPU (a block over 92%, or 85% on average) the two 303s drop their
 * oversampling (~12% of the CPU: a little aliasing on bright notes); after 3 s back under 65% it
 * returns. The platform reports each block's load after rendering it (engine_load, same context as engine_render); the change is
 * made at the start of the next block. Off during the PERF test, which measures the full cost. */
#define GUARD_ON_LAST 92u
#define GUARD_ON_AVG 85u
#define GUARD_OFF 65u
#define GUARD_CALM_FRAMES (3u * 44100u)
static uint8_t guard_on, guard_applied, guard_enabled = 1;
static uint32_t guard_avg_q8, guard_calm;
volatile uint32_t eng_guard_count;
void engine_guard_enable(int on) { guard_enabled = (uint8_t)(on != 0); }
int engine_guard_active(void) { return guard_on; }
float engine_fx_dl_wb(void) { return fx.dl_wb; }
int engine_fx_dl_ping(void) { return fx.dl_ping; }

/* the second core's own work (core2_job), in 24 MHz timer ticks: a running total only it writes, on a cache
 * line of its own. It stays out of eng_prof, which is the first core's, in plat_cycles() units. engine_load
 * takes what each block added, for the peak */
static struct {
    volatile uint32_t busy;
    uint32_t pad[15];
} c2 __attribute__((aligned(64)));
static uint32_t c2_seen;
static volatile uint32_t c2_peak;
uint32_t engine_c2_busy(void) { return c2.busy; }
uint32_t engine_c2_peak_pct(void)
{
    uint32_t p = c2_peak;
    c2_peak = 0;
    return p;
}

void engine_load(uint32_t pct, uint32_t frames)
{
    uint32_t busy = c2.busy, budget = frames * 240000u / 441u;    /* the block's length, 24 MHz ticks */
    if (budget) {
        uint32_t q = (busy - c2_seen) * 100u / budget;
        if (q > c2_peak)
            c2_peak = q;
    }
    c2_seen = busy;
    guard_avg_q8 = (guard_avg_q8 * 15u + pct * 256u) / 16u;
    if (!guard_enabled) {
        guard_on = 0;
        guard_calm = 0;
    } else if (!guard_on) {
        if (pct > GUARD_ON_LAST || guard_avg_q8 > GUARD_ON_AVG * 256u) {
            guard_on = 1;
            guard_calm = 0;
            eng_guard_count++;
        }
    } else if (pct >= GUARD_OFF || guard_avg_q8 >= GUARD_OFF * 256u) {
        guard_calm = 0;
    } else if ((guard_calm += frames) >= GUARD_CALM_FRAMES) {
        guard_on = 0;
    }
}
static void guard_apply(void)
{
    int k;
    if (guard_on == guard_applied)
        return;
    guard_applied = guard_on;
    for (k = 0; k < NBASS; k++)
        bass303_set_lite(&b303[k], guard_on);
}

/* mixer: per part Level, Rev send, Dly send, Pan */
static const x0x_param_t MIX_P[MX_NPARAMS] = {{"LEVEL", 127, 100, 0}, {"REV", 127, 0, 0}, {"DLY", 127, 0, 0},
                                               {"PAN", 127, 64, 0}};
static const char *const PART_NAMES[NPARTS] = {"303 A", "303 B", "STAB", "SUB", "PAD"};
static float mix_level[NPARTS], mix_rev[NPARTS], mix_dly[NPARTS];
/* pan: a balance law. Centre is full level on both sides (a centred mix is the mono one exactly);
 * turning toward a side fades the other out along a quarter cosine, the near side stays at 1 */
static float mix_pl[NPARTS], mix_pr[NPARTS];               /* centre (1) from engine_init */

/* ------------------------------------------------------- command queue --- */
/* uint32 commands, single producer (main loop) / single consumer (audio ISR):
 * type:4 | a:8 | b:8 | c:12 */
enum { C_PARAM_T0 = 0, C_BON = 8, C_BOFF, C_NOP };
#define CQ 1024u
static uint32_t cq[CQ];
static volatile uint32_t cq_w, cq_r;

static void cq_put(uint32_t type, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t w = cq_w;
    if (w - cq_r >= CQ)
        return;                        /* full: drop (a param flood; the mirror still has it) */
    cq[w % CQ] = (type << 28) | ((a & 0xFFu) << 20) | ((b & 0xFFu) << 12) | (c & 0xFFFu);
    __asm__ volatile("" ::: "memory");
    cq_w = w + 1;
}

/* FREEZE: a flag, not a command, so that a full queue cannot lose it and leave the keys and the sound apart */
static volatile uint8_t frz_req;        /* as last asked for (the main loop's) */
static uint8_t frz_done;                /* as the reverb was last told (the audio's) */
void engine_freeze(int on) { frz_req = (uint8_t)(on != 0); }
int engine_freeze_on(void) { return frz_req; }

/* ------------------------------------------------------------ params --- */
/* Return fxbus.h's parameter at T_FX's voice v, index i (engine.h), or -1 if there is none. */
static int fx_param_at(int v, int i)
{
    const int k = v * NPARAMS_MAX + i;
    return v >= 0 && i >= 0 && i < NPARAMS_MAX && k < fxbus_nparams() ? k : -1;
}

/* sound_t keeps NVOICES_MAX voices a target: the 303s, the mixer's parts and FX's 16-param voices must fit */
typedef char voices_fit[(NBASS <= NVOICES_MAX && NPARTS <= NVOICES_MAX &&
                         (FX_NPARAMS + NPARAMS_MAX - 1) / NPARAMS_MAX <= NVOICES_MAX) ? 1 : -1];
/* a pot's target is its command's type (cq_put): from C_BON up it would be read as a note */
typedef char targets_fit[(NTARGETS <= C_BON) ? 1 : -1];
/* a lane's track past MOT_PARTS never plays: the bar's (FX, master) is the last */
typedef char mot_tracks[(MOT_PARTS == NTRACKS) ? 1 : -1];

/* a T_SYN voice's params with engine fm (1: FM, on the STAB and the PAD; 0: the part's own) */
static int syn_nparams(int v, int fm)
{
    if (fm && (v == PART_STAB || v == PART_PAD))
        return fm_nparams();
    return v == PART_STAB ? stab_nparams() : v == PART_SUB ? sub_nparams() : v == PART_PAD ? pad_nparams() : 0;
}
static const x0x_param_t *syn_param(int v, int fm, int i)
{
    if (fm && (v == PART_STAB || v == PART_PAD))
        return fm_param(i);
    return v == PART_STAB ? stab_param(i) : v == PART_SUB ? sub_param(i) : v == PART_PAD ? pad_param(i) : 0;
}
/* the project's engine on part v is FM: whose params the UI and the CCs see, whatever is sounding (PERF TEST
 * plays a sound of its own) */
static int syn_fm_main(int v)
{
    return v >= 0 && v < NPARTS && mot_base_snd && SYN_TAG_IS_FM(mot_base_snd->v[T_SYN][v][SYN_TAG]);
}

int engine_nvoices(int t)
{
    switch (t) {
    case T_303: return NBASS;
    case T_FX: return (fxbus_nparams() + NPARAMS_MAX - 1) / NPARAMS_MAX;
    case T_MIX: return NPARTS;
    case T_SYN: return NPARTS;                           /* (voice 2: the STAB, 3: the SUB, 4: the PAD) */
    default: return 1;
    }
}

int engine_nparams(int t, int v)
{
    switch (t) {
    case T_303: return bass303_nparams();
    case T_FX: {
        const int n = fxbus_nparams() - v * NPARAMS_MAX;
        return v < 0 || n < 0 ? 0 : n > NPARAMS_MAX ? NPARAMS_MAX : n;
    }
    case T_MIX: return MX_NPARAMS;                       /* every part: Level, Rev send, Dly send */
    case T_MST: return master_nparams();
    case T_SYN: return syn_nparams(v, syn_fm_main(v));
    default: return 0;
    }
}

const x0x_param_t *engine_param(int t, int v, int i)
{
    switch (t) {
    case T_303: return bass303_param(i);
    case T_FX: return fxbus_param(fx_param_at(v, i));
    case T_MIX: return (i >= 0 && i < MX_NPARAMS) ? &MIX_P[i] : 0;
    case T_MST: return master_param(i);
    case T_SYN: return syn_param(v, syn_fm_main(v), i);
    default: return 0;
    }
}


/* a part's chord voice (stab.h), 0 if it has none; and its FM voice (fm.h), 0 unless FM is what it plays (ISR) */
static stab_t *syn_of(int p) { return p == PART_STAB ? &stab : p == PART_PAD ? &pad : 0; }
static fm_t *fm_of(int p)
{
    return (p == PART_STAB || p == PART_PAD) && SYN_TAG_IS_FM(syn_tag_isr[p]) ? &fmv[p == PART_PAD] : 0;
}

/* the part's engine tag arrived (ISR): another engine cuts the part, the new one from silence (its pots follow) */
static void syn_engine(int p, int tag)
{
    if (!syn_of(p) || tag == syn_tag_isr[p])
        return;
    if (!SYN_TAG_IS_FM(tag) && tag != (p == PART_STAB ? SYN_TAG_STAB : SYN_TAG_PAD))
        return;                                       /* (not one of this part's) */
    syn_tag_isr[p] = (uint8_t)tag;
    if (SYN_TAG_IS_FM(tag))
        fm_init(&fmv[p == PART_PAD]);
    else if (p == PART_STAB)
        stab_init(&stab);
    else
        stab_init_pad(&pad);
}

/* a part's voice: a note on or off (parts without one: nothing) */
static void voice_on(int p, int note, int acc, int slide)
{
    if (p < NBASS)
        bass303_note_on(&b303[p], note, acc, slide);
    else if (p == PART_SUB)
        sub_note_on(&subv, note, acc, slide);
    else if (fm_of(p))
        fm_note_on(fm_of(p), note, acc, slide);
    else if (syn_of(p))
        stab_note_on(syn_of(p), note, acc, slide);
}
static void voice_off(int p)
{
    if (p < NBASS)
        bass303_note_off(&b303[p]);
    else if (p == PART_SUB)
        sub_note_off(&subv);
    else if (fm_of(p))
        fm_note_off(fm_of(p));
    else if (syn_of(p))
        stab_note_off(syn_of(p));
}


const char *engine_voice_name(int t, int v)
{
    switch (t) {
    case T_303: return v ? "303 B" : "303 A";
    case T_MIX: return (v >= 0 && v < NPARTS) ? PART_NAMES[v] : "";
    case T_SYN: return (v >= NBASS && v < NPARTS) ? PART_NAMES[v] : "";
    case T_FX: return "FX";
    case T_MST: return "MASTER";
    default: return "";
    }
}

static void apply_param(int t, int v, int i, int val)    /* ISR */
{
    switch (t) {
    case T_303: if (v >= 0 && v < NBASS) bass303_set(&b303[v], i, val); break;
    case T_FX: fxbus_set(&fx, fx_param_at(v, i), val); break;
    case T_MIX:
        if (v < 0 || v >= NPARTS)
            break;
        if (i == MX_LEVEL)
            mix_level[v] = (float)val * (float)val / (100.0f * 100.0f);     /* 100 = unity, square law */
        else if (i == MX_REV)
            mix_rev[v] = (float)val / 127.0f;
        else if (i == MX_DLY)
            mix_dly[v] = (float)val / 127.0f;
        else if (i == MX_PAN)
            x0x_pan_gains(val, &mix_pl[v], &mix_pr[v]);
        break;
    case T_MST: master_set(&mst, i, val); break;
    case T_SYN:
        if (i == SYN_TAG)
            syn_engine(v, val);
        else if (v == PART_SUB)
            sub_set(&subv, i, val);
        else if (fm_of(v))
            fm_set(fm_of(v), i, val);
        else if (syn_of(v))
            stab_set(syn_of(v), i, val);
        break;
    default: break;
    }
}

void engine_set(int t, int v, int i, int val)
{
    cq_put((uint32_t)t, (uint32_t)v, (uint32_t)i, (uint32_t)val);
}

/* the output's scale: Felucca's -6 dBFS ceiling of the 24-bit codec (2^22), or its full scale (LOUD); the
 * clamp keeps an over from wrapping (normal: the codec's own full scale, as before) */
static volatile float out_scale = 4194303.0f, out_lim = 2.0f;
void engine_out_loud(int on)
{
    out_scale = on ? 8388607.0f : 4194303.0f;
    out_lim = on ? 1.0f : 2.0f;
}

/* USB AUDIO FULL (#12): the render at full level, for the USB tap, and the MASTER knob after it, for
 * the speaker, headphones and line out (with the master's ~10 ms glide). The limiter then works at
 * full level too: turned down, the FM-1 plays what it sends, quieter. */
static volatile int usb_full;
static float vol_after = -1.0f;
void engine_usb_full(int on) { usb_full = on; }

void engine_volume(int32_t *out_lr, uint32_t n)
{
    float vol = (float)plat_master() / 4096.0f, v = vol_after < 0.0f ? vol : vol_after;
    uint32_t i;
    if (!usb_full) {
        vol_after = -1.0f;
        return;
    }
    for (i = 0; i < n; i++) {
        if (v != vol) {
            v += (vol - v) * 0.0022651f;
            if (fm_fabsf(vol - v) < 1e-5f)
                v = vol;
        }
        out_lr[2u * i] = (int32_t)((float)out_lr[2u * i] * v);
        out_lr[2u * i + 1u] = (int32_t)((float)out_lr[2u * i + 1u] * v);
    }
    vol_after = v;
}

/* the T_SYN voices there are: each part's engine tag and factory sends (stabs ring in the room and the echo,
 * the pad lies deep in the room, the sub stays dry) */
static const struct { uint8_t part, tag, rev, dly; } SYN[] = {{PART_STAB, SYN_TAG_STAB, 30, 40},
                                                               {PART_SUB, SYN_TAG_SUB, 0, 0},
                                                               {PART_PAD, SYN_TAG_PAD, 70, 20}};
#define NSYN ((int)(sizeof SYN / sizeof SYN[0]))

void engine_sound_defaults(sound_t *s)
{
    int t, v, i;
    uint8_t *z = (uint8_t *)s;
    for (i = 0; i < (int)sizeof *s; i++)
        z[i] = 0;
    for (t = 0; t < NTARGETS; t++)
        for (v = 0; v < engine_nvoices(t) && v < NVOICES_MAX; v++)
            for (i = 0; i < NPARAMS_MAX; i++) {           /* (T_SYN: each part's own engine, whatever plays now) */
                const x0x_param_t *p = t == T_SYN ? (i < syn_nparams(v, 0) ? syn_param(v, 0, i) : 0)
                                                  : i < engine_nparams(t, v) ? engine_param(t, v, i) : 0;
                if (p)
                    s->v[t][v][i] = p->def;
            }
    /* the factory mix: big beat (Chemical Brothers, Fatboy Slim). The 303 screams through its RAT; the
     * master squeezes. Each engine's own voicing (its pot defaults) is left as its original;
     * only these are X0X's. */
    for (v = 0; v < NBASS; v++) {                    /* acid: low cutoff, high resonance, a long sweep, RAT */
        s->v[T_303][v][BASS303_CUTOFF] = 48;
        s->v[T_303][v][BASS303_RESO] = 100;
        s->v[T_303][v][BASS303_ENVMOD] = 85;
        s->v[T_303][v][BASS303_ACCENT] = 100;
        s->v[T_303][v][BASS303_VOLUME] = 110;
        s->v[T_303][v][BASS303_DRIVE] = 110;
        s->v[T_303][v][BASS303_DRVTYPE] = 2;
        s->v[T_MIX][PART_303A + v][MX_LEVEL] = 74;   /* the RAT makes it dense: -5 dB (square law) */
        s->v[T_MIX][PART_303A + v][MX_DLY] = v ? 60 : 80;
        s->v[T_MIX][PART_303A + v][MX_REV] = 12;
    }
    s->v[T_FX][0][FX_DL_TYPE] = 1;                   /* tape delay, dotted eighths */
    s->v[T_MST][0][MST_RATIO] = 4;                   /* 4:1 */
    s->v[T_MST][0][MST_THRESH] = 64;                 /* -24 dB */
    s->v[T_MST][0][MST_MAKEUP] = 85;                 /* +16 dB: into the limiter */
    s->v[T_MST][0][MST_ATTACK] = 85;                 /* 10 ms: faster grabbed each attack hard enough to click */
    s->v[T_MST][0][MST_RELEASE] = 58;                /* 100 ms: it breathes with the beat */
    s->v[T_MST][0][MST_COMP1] = 95;                  /* the one-knob COMP's nearest to the squash above */
    s->v[T_FX][1][0] = (uint8_t)(16 + s->v[T_FX][0][FX_DL_WEAR] * 111 / 127);   /* TAPE (ui.c R_TAPE): on, its wear */
    for (i = 0; i < NSYN; i++) {
        s->v[T_SYN][SYN[i].part][SYN_TAG] = SYN[i].tag;
        s->v[T_MIX][SYN[i].part][MX_REV] = SYN[i].rev;
        s->v[T_MIX][SYN[i].part][MX_DLY] = SYN[i].dly;
    }
}

uint32_t engine_sound_check(sound_t *s)
{
    uint32_t reset = 0;
    int i, k;
    for (k = 0; k < NSYN; k++) {
        const int v = SYN[k].part;
        if (s->v[T_SYN][v][SYN_TAG] == SYN[k].tag || (v != PART_SUB && SYN_TAG_IS_FM(s->v[T_SYN][v][SYN_TAG])))
            continue;                                /* saved with one of its engines */
        if (!s->v[T_SYN][v][SYN_TAG] && !s->v[T_MIX][v][MX_REV] && !s->v[T_MIX][v][MX_DLY]) {
            s->v[T_MIX][v][MX_REV] = SYN[k].rev;     /* saved before the part had a voice, its sends never */
            s->v[T_MIX][v][MX_DLY] = SYN[k].dly;     /* set: the factory's */
        }
        for (i = 0; i < NPARAMS_MAX; i++) {          /* another engine's, or none: its defaults */
            const x0x_param_t *p = syn_param(v, 0, i);
            s->v[T_SYN][v][i] = p ? p->def : 0;
        }
        s->v[T_SYN][v][SYN_TAG] = SYN[k].tag;
        reset |= 1u << v;
    }
    return reset;
}

void engine_apply_sound(const sound_t *s)
{
    int t, v, i;
    engine_set(T_MST, 0, MST_COMP1, s->v[T_MST][0][MST_COMP1]);   /* the macros first: the pots they set */
    engine_set(T_MST, 0, MST_DJF, s->v[T_MST][0][MST_DJF]);       /* follow as saved (a project's own sound) */
    for (t = 0; t < NTARGETS; t++)
        for (v = 0; v < engine_nvoices(t) && v < NVOICES_MAX; v++)
            if (t == T_SYN)
                engine_apply_voice(s, v);
            else
                for (i = 0; i < engine_nparams(t, v) && i < NPARAMS_MAX; i++)
                    if (t != T_MST || i < MST_COMP1)
                        engine_set(t, v, i, s->v[t][v][i]);
}

void engine_apply_voice(const sound_t *s, int v)
{
    int i, k;
    for (k = 0; k < NSYN && SYN[k].part != v; k++)
        ;
    if (k == NSYN)
        return;                                      /* (no voice of its own) */
    engine_set(T_SYN, v, SYN_TAG, s->v[T_SYN][v][SYN_TAG]);   /* first: the engine the pots below are for */
    for (i = 0; i < syn_nparams(v, SYN_TAG_IS_FM(s->v[T_SYN][v][SYN_TAG])) && i < SYN_TAG; i++)   /* s's engine */
        engine_set(T_SYN, v, i, s->v[T_SYN][v][i]);
}

int engine_syn_engine(sound_t *s, int v, unsigned tag)
{
    int i;
    const int fm = SYN_TAG_IS_FM(tag);
    if (v != PART_STAB && v != PART_PAD)
        return 0;
    if (!fm && tag != (v == PART_STAB ? SYN_TAG_STAB : SYN_TAG_PAD))
        return 0;
    for (i = 0; i < SYN_TAG; i++) {
        const x0x_param_t *p = i < syn_nparams(v, fm) ? syn_param(v, fm, i) : 0;
        s->v[T_SYN][v][i] = !p ? 0 : fm ? fm_start_pots((int)(tag - SYN_TAG_FM0))[i] : p->def;
    }
    s->v[T_SYN][v][SYN_TAG] = (uint8_t)tag;
    return 1;
}

void engine_bass_on(int part, int note, int accent, int slide)   /* any part's voice (the UI's keys) */
{
    cq_put(C_BON, (uint32_t)part, (uint32_t)note, (uint32_t)((accent ? 1 : 0) | (slide ? 2 : 0)));
}
void engine_bass_off(int part) { cq_put(C_BOFF, (uint32_t)part, 0, 0); }

/* ------------------------------------------------------- sequencer sink --- */
/* probability: each part's chance on the step playing now, set by its T_PROB lane before the step fires
 * (motion_step runs first); 100 = always */
static uint8_t prob[NPARTS];
static uint32_t prob_rng = 0x2545F491u;
static int prob_skip(int part)                        /* ISR: 1 = this step does not play */
{
    uint32_t p = prob[part];
    if (p > 100u && p < PROB_COND + PROB_NCOND) {      /* A:B: the A-th of every B passes (seq_track_t.bars) */
        int a, b;
        prob_cond((int)p - PROB_COND, &a, &b);
        return (int)(seq.t[TRK_BASS0 + part].bars % (uint32_t)b) != a - 1;
    }
    if (p >= 100u)
        return 0;
    prob_rng ^= prob_rng << 13;
    prob_rng ^= prob_rng >> 17;
    prob_rng ^= prob_rng << 5;
    return prob_rng % 100u >= p;
}
#ifdef X0X_HOST
uint32_t eng_host_played;              /* the simulator's tests: sequenced 303 notes that sounded */
int eng_host_pot(int p, int i) { return b303[p].pot[i]; }   /* and the value 303 p plays its pot i with */
#endif
static int s_bon(void *x, int p, int note, int acc, int sl)
{
    (void)x;
    if (prob_skip(p)) {                               /* skipped: a rest */
        voice_off(p);
        return 0;
    }
#ifdef X0X_HOST
    if (p < NBASS)
        eng_host_played++;
#endif
    voice_on(p, note, acc, sl);
    return 1;
}
static void s_boff(void *x, int p) { (void)x; voice_off(p); }
static void s_midi(void *x, uint8_t st, uint8_t d1, uint8_t d2)
{
    uint32_t cin = st >= 0xF0 ? 0x0Fu : (uint32_t)(st >> 4);
    (void)x;
    plat_midi_out(cin | ((uint32_t)st << 8) | ((uint32_t)d1 << 16) | ((uint32_t)d2 << 24));
}
static void s_step(void *x, int t, int p)
{
    (void)x;
    eng_step[t] = (uint8_t)p;
    if (mot_on)
        motion_step(&mot, t, seq.ppat[t], p, seq_next_step(&seq, t, p), seq_part_len(&seq, t));
}

/* --------------------------------------------------------------- motion --- */
static int mot_base(void *x, int t, int v, int i)
{
    (void)x;
    if (t >= NTARGETS)
        return 100;                                   /* T_PROB: always */
    return mot_base_snd ? mot_base_snd->v[t][v][i] : 0;
}
static void cc_motion(int t, int v, int i, int val);
static void mot_apply(void *x, int t, int v, int i, int val)
{
    (void)x;
    if (t == T_PROB) {
        if ((v >> 4) < NPARTS)
            prob[v >> 4] = (uint8_t)val;
    } else if (t < NTARGETS) {
        apply_param(t, v, i, val);
        cc_motion(t, v, i, val);                      /* CC OUT ALL: what the lane plays goes out too */
    }
}

int engine_motion_part(int t, int v)
{
    switch (t) {
    case T_303: return v < NBASS ? PART_303A + v : TRK_BAR;
    case T_MIX:
    case T_SYN: return v < NPARTS ? v : TRK_BAR;
    case T_PROB: return (v >> 4) < NPARTS ? v >> 4 : TRK_BAR;
    default: return TRK_BAR;                      /* FX, master: the bar */
    }
}
int engine_motion_value(int k) { return motion_value(&mot, k); }
void engine_motion_rec(int k) { motion_req_rec(&mot, k); }
void engine_motion_hold(int k) { motion_req_hold(&mot, k); }
static const seq_sink_t SINK = {s_bon, s_boff, s_midi, s_step, 0};

/* ------------------------------------------------------------- MIDI CC --- */
/* The fixed CC map (engine.h). A part's CCs on its own channel, the mixer's, the FX's and the master's on
 * MIX MIDI CH. In: the ISR passes each CC to the main loop through a ring (ui.c midicc.c sets it as its
 * knob). Out: the main loop sends what is changed by hand, the ISR what the lanes play (ALL), notes first. */
static const uint8_t BASS_CC[BASS303_NPARAMS] = {16, 17, 18, 19, 20, 21, 24, 25, 22, 26, 23, 27};
static const uint8_t MIX_CC[MX_NPARAMS] = {7, 91, 93, 10};   /* a part's level, sends, pan */
#define STAB_CC0 16                                     /* the STAB's and SUB's knobs, in page order: 16-27; the PAD's: 16-30 */
#define MIX_LEVEL_CC 102                                /* MIX MIDI CH: the parts' levels, 102-106 */
static const struct { uint8_t cc, t, v, i; } MIXCH_MAP[] = {   /* MIX MIDI CH; the aliases last */
    {16, T_FX, 0, FX_DRIVE},       {17, T_MST, 0, MST_COMP1},    {19, T_MST, 0, MST_DJF},
    {71, T_MST, 0, MST_RESO},      {20, T_FX, 0, FX_RV_DECAY},   {21, T_FX, 0, FX_RV_TONE},
    {22, T_FX, 0, FX_DL_TIME},     {23, T_FX, 0, FX_DL_FDBK},    {24, T_FX, 0, FX_DL_TONE},
    {25, T_FX, 1, 0},              {74, T_MST, 0, MST_DJF}};
#define MIXCH_SENT 10                                   /* the entries before the aliases */
static volatile uint8_t cc_mode POOL, cc_mix POOL;      /* CC OUT; MIX MIDI CH 0-15 (SEQ_CH_OFF: none) */
void engine_cc_config(int mode, int mix_ch)
{
    cc_mode = (uint8_t)mode;
    cc_mix = (uint8_t)mix_ch;
}
int engine_cc_chan(int role) { return role < NPARTS ? seq.ch[role] : cc_mix; }

int engine_cc_param(int role, int cc, int *t, int *v, int *i)
{
    uint32_t k;
    int p = -1;
    *v = 0;
    if (role < NPARTS)
        for (k = 0; k < MX_NPARAMS; k++)
            if (MIX_CC[k] == cc) {
                *t = T_MIX;
                *v = role;
                *i = (int)k;
                return 1;
            }
    switch (role) {
    case PART_303A:
    case PART_303B:
        *t = T_303;
        *v = role - PART_303A;
        p = cc == 74 ? BASS303_CUTOFF : cc == 71 ? BASS303_RESO : cc == 75 ? BASS303_DECAY : -1;   /* the aliases */
        for (k = 0; p < 0 && k < BASS303_NPARAMS; k++)
            if (BASS_CC[k] == cc)
                p = (int)k;
        *i = p;
        return p >= 0;
    case CC_ROLE_MIX:
        if (cc >= MIX_LEVEL_CC && cc < MIX_LEVEL_CC + NPARTS) {
            *t = T_MIX;
            *v = cc - MIX_LEVEL_CC;
            *i = MX_LEVEL;
            return 1;
        }
        for (k = 0; k < sizeof MIXCH_MAP / sizeof MIXCH_MAP[0]; k++)
            if (MIXCH_MAP[k].cc == cc) {
                *t = MIXCH_MAP[k].t;
                *v = MIXCH_MAP[k].v;
                *i = MIXCH_MAP[k].i;
                return 1;
            }
        return 0;
    case PART_STAB:
    case PART_SUB:
    case PART_PAD:
        *t = T_SYN;
        *v = role;
        if (role == PART_SUB)                           /* the aliases, as on the 303s: 75 is a 303's DECAY, */
            p = cc == 74 ? SUB_CUTOFF : cc == 71 ? SUB_RESO : cc == 75 ? SUB_DECAY : -1;     /* here the SUB's, */
        else if (!syn_fm_main(role))                    /* there the filter envelope's (FM: no filter, */
            p = cc == 74 ? STAB_CUTOFF : cc == 71 ? STAB_RESO : cc == 75 ? STAB_FDECAY : -1;   /* no aliases) */
        if (p < 0 && cc >= STAB_CC0 && cc < STAB_CC0 + engine_nparams(T_SYN, role))
            p = cc - STAB_CC0;
        *i = p;
        return p >= 0;
    default:
        return 0;
    }
}

static int cc_of(int t, int v, int i, int *role, int fm)   /* fm: a T_SYN voice's engine */
{
    uint32_t k;
    switch (t) {
    case T_MIX:
        *role = v;
        return v >= 0 && v < NPARTS && i >= 0 && i < MX_NPARAMS ? MIX_CC[i] : -1;
    case T_303:
        *role = PART_303A + v;
        return v >= 0 && v < NBASS && i >= 0 && i < BASS303_NPARAMS ? BASS_CC[i] : -1;
    case T_SYN:
        *role = v;
        return i >= 0 && i < syn_nparams(v, fm) ? STAB_CC0 + i : -1;
    default:
        *role = CC_ROLE_MIX;
        for (k = 0; k < MIXCH_SENT; k++)
            if (MIXCH_MAP[k].t == t && MIXCH_MAP[k].v == v && MIXCH_MAP[k].i == i)
                return MIXCH_MAP[k].cc;
        return -1;
    }
}

int engine_cc_of(int t, int v, int i, int *role)
{
    return cc_of(t, v, i, role, t == T_SYN && syn_fm_main(v));
}

static int cc_scaled(int t, int v, int i, int val, int fm)   /* a pot's value as 0..127 */
{
    const x0x_param_t *d = t == T_SYN ? syn_param(v, fm, i) : engine_param(t, v, i);
    int max = d && d->max ? d->max : 127;
    return (val * 127 + max / 2) / max;
}
static void cc_put(int ch, int cc, int val, int isr)
{
    uint32_t pkt = 0x0Bu | (uint32_t)(0xB0 | ch) << 8 | (uint32_t)cc << 16 | (uint32_t)val << 24;
    if (isr)
        plat_midi_out(pkt);
    else
        plat_midi_out_main(pkt);
}
/* a parameter's CC out, on its part's channel or MIX MIDI CH (a part's level also on MIX MIDI CH's 102-106):
 * the packets sent, 0 none */
static int cc_out(int t, int v, int i, int val, uint32_t *key, int isr)
{
    const int fm = t == T_SYN && (isr ? fm_of(v) != 0 : syn_fm_main(v));   /* the ISR: what plays */
    int role, cc = cc_of(t, v, i, &role, fm), ch, x, n = 0;
    if (cc < 0)
        return 0;
    x = cc_scaled(t, v, i, val, fm);
    x = x < 0 ? 0 : x > 127 ? 127 : x;
    ch = engine_cc_chan(role);
    if (ch < 16) {
        cc_put(ch, cc, x, isr);
        *key = (uint32_t)ch << 16 | (uint32_t)cc << 8 | (uint32_t)x;
        n++;
    }
    if (t == T_MIX && i == MX_LEVEL && cc_mix < 16) {
        cc_put(cc_mix, MIX_LEVEL_CC + v, x, isr);
        if (!n)
            *key = (uint32_t)cc_mix << 16 | (uint32_t)(MIX_LEVEL_CC + v) << 8 | (uint32_t)x;
        n++;
    }
    return n;
}
#define CC_ROOM 16                                      /* the out queue keeps this much for the notes */
int engine_cc_send(int t, int v, int i, int val)
{
    uint32_t key;
    if (cc_mode == CC_OUT_OFF || plat_midi_out_room() < CC_ROOM + 2)
        return 0;
    return cc_out(t, v, i, val, &key, 0);
}

/* ALL: the lanes' CCs, at most CC_LANES_BLOCK a block and only with room for the notes left; the last
 * CC_ECHO_N sent, so a DAW sending them back is not taken for a hand on the knob */
#define CC_LANES_BLOCK 4
#define CC_ECHO_N 16u
static uint8_t cc_lanes_sent POOL;
static volatile uint32_t cc_echo[CC_ECHO_N] POOL;
static uint8_t cc_echo_w POOL;
static void cc_motion(int t, int v, int i, int val)    /* ISR */
{
    uint32_t key = 0;
    int n;
    if (cc_mode != CC_OUT_ALL || cc_lanes_sent + (t == T_MIX && i == MX_LEVEL ? 2 : 1) > CC_LANES_BLOCK ||
        plat_midi_out_room() < CC_ROOM + 2)
        return;                                         /* (a level goes out twice: its part's 7 and 102-106) */
    n = cc_out(t, v, i, val, &key, 1);
    if (n) {
        cc_lanes_sent = (uint8_t)(cc_lanes_sent + n);
        cc_echo[cc_echo_w++ % CC_ECHO_N] = key | 1u << 24;
    }
}
int engine_cc_echo(uint32_t pkt)
{
    uint32_t key = (pkt >> 8 & 15u) << 16 | (pkt >> 16 & 0x7Fu) << 8 | (pkt >> 24 & 0x7Fu) | 1u << 24, k;
    if (cc_mode != CC_OUT_ALL)
        return 0;
    for (k = 0; k < CC_ECHO_N; k++)
        if (cc_echo[k] == key)
            return 1;
    return 0;
}

/* the CCs that came in, for the main loop (raw USB-MIDI packets); full, the newest is dropped */
#define CC_INQ 32u
static volatile uint32_t cc_inq[CC_INQ] POOL;
static volatile uint8_t cc_in_w POOL, cc_in_r POOL;
static void cc_in_put(uint32_t pkt)
{
    uint8_t w = cc_in_w;
    if ((uint8_t)(w - cc_in_r) >= CC_INQ)
        return;
    cc_inq[w % CC_INQ] = pkt;
    __asm__ volatile("" ::: "memory");
    cc_in_w = (uint8_t)(w + 1u);
}
int engine_cc_take(uint32_t *pkt)
{
    uint8_t r = cc_in_r;
    if (r == cc_in_w)
        return 0;
    *pkt = cc_inq[r % CC_INQ];
    __asm__ volatile("" ::: "memory");
    cc_in_r = (uint8_t)(r + 1u);
    return 1;
}

/* ------------------------------------------------------- Program Change in --- */
/* PC IN CH and the PC MAP (GLO): a Program Change on that channel plays the pattern the map gives it, so
 * X0X follows another box's pattern changes (a drum machine sending one as it changes pattern). PCs on
 * other channels, and unmapped ones, change nothing. */
static volatile uint8_t pc_ch1 POOL;   /* PC IN CH + 1; 0 = OFF */
static const uint8_t *volatile pc_map POOL;   /* NPC entries: 0 nothing, 1-NPAT the pattern */
static volatile uint8_t pc_last POOL, pc_seen POOL;   /* the last PC on PC IN CH, and how many came (UI) */
static uint8_t pc_taken POOL;
static const pattern_t *pc_pats POOL;   /* the project's patterns: the map's numbers are theirs */
void engine_pc_config(int ch, const uint8_t *map)
{
    pc_map = map;
    pc_ch1 = (uint8_t)(ch >= 0 && ch < 16 ? ch + 1 : 0);
}
int engine_pc_take(int *pc)
{
    uint8_t n = pc_seen;
    if (n == pc_taken)
        return 0;
    pc_taken = n;
    *pc = pc_last;
    return 1;
}
/* What a mapped PC does, in this one place: every part cues the pattern for the next bar (at once
 * when stopped) and a chain ends, as turning PRESETS on HOME does. Not settled: whether the sender's PC
 * comes when its pattern is picked or when it switches is unmeasured, and the latter would want the
 * pattern at once, on the downbeat, instead. ISR: flag writes only */
static void pc_follow(int p)
{
    seq_chain(&seq, 0, 0);
    seq_cue(&seq, p);
}
static void pc_in(int pc)              /* ISR */
{
    const uint8_t *map = pc_map;
    int p = map ? map[pc] : 0;
    pc_last = (uint8_t)pc;
    pc_seen++;
    if (!p || p > NPAT || seq_song_playing(&seq) ||   /* a song playing decides itself; the PERF */
        seq.pat != pc_pats)                            /* test's own three patterns are not the map's */
        return;
    pc_follow(p - 1);
}

/* ---------------------------------------------------------------- MIDI in --- */
static uint8_t midi_held[NPARTS];      /* the note held from MIDI + 1 (0: none), for legato = slide */

static void midi_in(uint32_t pkt)
{
    uint8_t st = (uint8_t)(pkt >> 8), d1 = (uint8_t)(pkt >> 16) & 0x7F, d2 = (uint8_t)(pkt >> 24) & 0x7F;
    uint8_t ch = st & 0x0F, ty = st & 0xF0;
    int k;
    switch (st) {
    case 0xF8: seq_ext_clock(&seq); return;
    case 0xFA: seq_start(&seq); return;
    case 0xFB: seq_continue(&seq); return;
    case 0xFC: seq_stop(&seq); return;
    default: break;
    }
    if (ty == 0xC0) {
        if (pc_ch1 == ch + 1u)
            pc_in(d1);
        return;
    }
    if (ty == 0xB0) {
        if (d1 == 120 || d1 == 123) {                   /* all sound / notes off: the part's MIDI-held notes */
            for (k = 0; k < NPARTS; k++)
                if (seq.ch[TRK_BASS0 + k] == ch && midi_held[k]) {
                    voice_off(k);
                    midi_held[k] = 0;
                }
        } else
            cc_in_put(pkt);                             /* the main loop's (ui.c midicc.c) */
        return;
    }
    if (ty == 0x90 && d2 == 0)
        ty = 0x80;
    for (k = 0; k < NPARTS; k++)                        /* overlapping notes slide */
        if (seq.ch[TRK_BASS0 + k] == ch) {
            if (ty == 0x90) {
                voice_on(k, d1, d2 >= 100, midi_held[k] != 0);
                midi_held[k] = (uint8_t)(d1 + 1u);
            } else if (ty == 0x80 && midi_held[k] == d1 + 1u) {
                voice_off(k);
                midi_held[k] = 0;
            }
        }
}

/* ---------------------------------------------------------------- render --- */
static void drain(void)
{
    uint32_t r = cq_r, pkt;
    int guard = 64;
    while (r != cq_w) {
        uint32_t c = cq[r % CQ], type = c >> 28, a = (c >> 20) & 0xFFu, b = (c >> 12) & 0xFFu, v = c & 0xFFFu;
        r++;
        if (type < (uint32_t)C_BON)
            apply_param((int)type, (int)a, (int)b, (int)v);
        else if (type == C_BON)
            voice_on((int)a, (int)b, (int)(v & 1u), (int)((v >> 1) & 1u));
        else if (type == C_BOFF)
            voice_off((int)a);
    }
    cq_r = r;
    if (frz_req != frz_done) {                          /* (after the pots: a release fades to their tone) */
        frz_done = frz_req;
        fxbus_freeze(&fx, frz_done);
    }
    while (guard-- && plat_midi_in(&pkt))
        midi_in(pkt);
}

static float part_peak[NPARTS];
__attribute__((noinline)) static void meter(int p, const float *x, float g, uint32_t n)
{
    uint32_t i;
    float pk = part_peak[p];
    for (i = 0; i < n; i++) {
        float a = fm_fabsf(x[i]) * g;
        if (a > pk)
            pk = a;
    }
    part_peak[p] = pk;
}

/* dry into L and R by the part's pan; the sends stay mono (the reverb and delay make the width) */
/* a mix gain that glides to its target (one pole, ~10 ms) instead of stepping each block, which
 * zippered on quick turns of LEVEL, PAN or a send. cur < 0: never used, takes the target at once
 * (no fade-in at boot); settled, cur IS the target, so the product is the unsmoothed one exactly */
typedef struct { float cur, tgt; } glide_t;
#define GLIDE_A 0.0022651f                                /* 1 - exp(-1 / (10 ms * 44.1 kHz)) */
static void glide_set(glide_t *g, float t)
{
    g->tgt = t;
    if (g->cur < 0.0f)
        g->cur = t;
}
__attribute__((noinline)) static void add_glide(float *dst, const float *src, glide_t *g, uint32_t n)
{
    uint32_t i;
    float c = g->cur, t = g->tgt;
    if (c == t) {
        if (c != 0.0f)
            for (i = 0; i < n; i++)
                dst[i] += src[i] * c;
        return;
    }
    for (i = 0; i < n; i++) {
        c += (t - c) * GLIDE_A;
        dst[i] += src[i] * c;
    }
    if (fm_fabsf(t - c) < 1e-5f)
        c = t;
    g->cur = c;
}
/* each part's gains: dry left and right, its reverb and delay sends */
enum { GL_L, GL_R, GL_REV, GL_DLY, GL_N };
static glide_t mix_glide[NPARTS][GL_N];                    /* never used (cur -1) from engine_init */
static void mix_targets(int p, float g)                     /* g: the part level */
{
    glide_set(&mix_glide[p][GL_L], g * mix_pl[p]);
    glide_set(&mix_glide[p][GL_R], g * mix_pr[p]);
    glide_set(&mix_glide[p][GL_REV], g * mix_rev[p]);
    glide_set(&mix_glide[p][GL_DLY], g * mix_dly[p]);
}

#if X0X_DEBUG
/* development: what one block cost, for the worst-block record (main_fm1.c render_block) */
volatile uint32_t eng_dbg_wait, eng_dbg_nsub;  /* 24 MHz ticks waiting for core 1, stretches */
#endif

/* the mix of one stretch between two events: dry left and right, the reverb and delay sends */
static float dry_l[256], dry_r[256], rev[256], dly[256];
/* the block as it plays out; before the FX write it, each stretch's 303 A (out_l) and 303 B (out_r) */
static float out_l[256], out_r[256];

/* the second core's job (or the first's, after 303 A, with one core): 303 B's stretch into out_r, the
 * STAB's into syn_buf, the SUB's into sub_buf and the PAD's into pad_buf. arg: bits 0..8 the samples, bits 9..16 the stretch's first,
 * bit 17 on the second core, which times itself with the 24 MHz timer (c2: the cycle counter is the first
 * core's). PERF's 303B+SYN stage is the first core's wait for it, or with one core the four voices */
#define JOB_CORE2 (1u << 17)
/* the STAB's or the PAD's stretch, from the engine it has (not inlined: core2_job's frame, under 303 B's on the
 * second core's stack, stays as small as it was) */
__attribute__((noinline)) static void syn_render(int p, float *out, int n)
{
    fm_t *f = fm_of(p);
    if (f)
        fm_render(f, out, n);                         /* (idle: zeros, near enough free) */
    else
        stab_render(syn_of(p), out, n);
}
static void core2_job(uint32_t arg)
{
    int other = (arg & JOB_CORE2) != 0;
    uint32_t t0 = other ? plat_ticks24() : plat_cycles(), at = arg >> 9 & 0xFFu;
    int n = (int)(arg & 0x1FFu);
    bass303_render(&b303[1], out_r + at, n);
    syn_render(PART_STAB, syn_buf + at, n);
    sub_render(&subv, sub_buf + at, n);
    syn_render(PART_PAD, pad_buf + at, n);
    if (other)
        c2.busy += plat_ticks24() - t0;
    else
        PROF_ADD(PR_303B, t0);
}

/* one stretch from sample `at`: 303 A here while the second core renders 303 B, the STAB, the SUB and the PAD,
 * then each mixed in, in part order (303 A first: the same sums either way) */
#define NVOICE NPARTS                                     /* every part has a voice */
static void render_sub(uint32_t at, uint32_t n)
{
    static const uint8_t VPART[NVOICE] = {PART_303A, PART_303B, PART_STAB, PART_SUB, PART_PAD};
    float *bb[NVOICE] = {out_l + at, out_r + at, syn_buf + at, sub_buf + at, pad_buf + at};
    int idle[NVOICE], b;
    uint32_t arg = n | at << 9, i, pt;
    int on2;
    idle[0] = b303[0].idle;                               /* idle: the render writes zeros. Read before the */
    idle[1] = b303[1].idle;                               /* second core has them */
    idle[2] = fm_of(PART_STAB) ? fmv[0].idle : stab.idle;
    idle[3] = subv.idle;
    idle[4] = fm_of(PART_PAD) ? fmv[1].idle : pad.idle;
    on2 = plat_cpu2_run(core2_job, arg | JOB_CORE2);
    for (i = 0; i < n; i++)
        dry_l[i] = dry_r[i] = rev[i] = dly[i] = 0.0f;
    {
        PROF_T(pa);
        bass303_render(&b303[0], bb[0], (int)n);
        PROF_ADD(PR_303A, pa);
    }
    pt = plat_cycles();
#if X0X_DEBUG
    eng_dbg_nsub++;
    {
        uint32_t w0 = plat_ticks24();
        int failed = on2 && plat_cpu2_wait();
        eng_dbg_wait += plat_ticks24() - w0;
        if (failed)
            on2 = 0;
    }
    if (!on2)
#else
    if (!on2 || plat_cpu2_wait())
#endif
        core2_job(arg);                                   /* one core (or the second failed): here */
    else
        PROF_ADD(PR_303B, pt);                            /* what the first core waited for the second */
    for (b = 0; b < NVOICE; b++) {
        int p = VPART[b];
        if (idle[b])
            continue;
        mix_targets(p, mix_level[p]);
        add_glide(dry_l, bb[b], &mix_glide[p][GL_L], n);
        add_glide(dry_r, bb[b], &mix_glide[p][GL_R], n);
        add_glide(rev, bb[b], &mix_glide[p][GL_REV], n);
        add_glide(dly, bb[b], &mix_glide[p][GL_DLY], n);
        meter(p, bb[b], mix_level[p], n);
    }
    {
        PROF_T(pf);
        fxbus_process_st(&fx, dry_l, dry_r, rev, dly, bb[0], bb[1], (int)n);
        PROF_ADD(PR_FX, pf);
    }
}

void engine_render(int32_t *out_lr, uint32_t n)
{
    uint32_t done = 0, i;
    float vol = usb_full ? 1.0f : (float)plat_master() / 4096.0f;   /* (FULL: engine_volume) */
    int p;
    if (n > 256u)
        n = 256u;
    eng_prof_frames += n;
    cc_lanes_sent = 0;
    if ((mot_was_on && !mot_on) || mot_release_req) {   /* motion off, or its lanes replaced: knobs back */
        mot_release_req = 0;
        motion_release(&mot);
    }
    mot_was_on = mot_on;
    guard_apply();
    {
        PROF_T(pt);
        drain();
        if (mot_on)
            motion_tick(&mot, n);
        fxbus_set_bpm(&fx, seq_tempo_steady(&seq));   /* (an external clock's, held steady: #51) */
        stab_set_bpm(&pad, seq_tempo_steady(&seq));   /* (the PAD's RISE counts bars) */
        seq_advance(&seq, 0, &SINK);
        PROF_ADD(PR_SEQ, pt);
    }
    while (done < n) {
        uint32_t k = seq_until_event(&seq, n - done);
        render_sub(done, k);
        {
            PROF_T(pt);
            seq_advance(&seq, k, &SINK);
            PROF_ADD(PR_SEQ, pt);
        }
        done += k;
    }
    if (mot_playing && !seq.playing)                     /* stopped: every knob back to its own value */
        motion_release(&mot);
    mot_playing = seq.playing;
    {
        PROF_T(pt);
        master_process_st(&mst, out_l, out_r, (int)n, vol);
        PROF_ADD(PR_MST, pt);
    }
    for (i = 0; i < n; i++) {
        float l = out_l[i], r = out_r[i];            /* (out_scale: NORMAL 2^22, Felucca's; LOUD 2^23) */
        l = l > out_lim ? out_lim : l < -out_lim ? -out_lim : l;
        r = r > out_lim ? out_lim : r < -out_lim ? -out_lim : r;
        out_lr[2u * i] = (int32_t)(l * out_scale);
        out_lr[2u * i + 1u] = (int32_t)(r * out_scale);
        if (i & 1u)
            eng_scope[eng_scope_w++ & (SCOPE_N - 1u)] = (int16_t)((out_l[i] + out_r[i]) * 16383.5f);
    }
    for (p = 0; p < NPARTS; p++) {                      /* meters: peak hold, ~300 ms decay at the UI */
        uint32_t q = (uint32_t)(fm_minf(part_peak[p], 1.0f) * 32767.0f);
        if (q > eng_peak[p])
            eng_peak[p] = (uint16_t)q;
        part_peak[p] = 0.0f;
    }
}

float engine_gr_db(void) { return mst.gr_view; }
void engine_master_format(int i, char *buf) { master_format(&mst, i, buf); }

void engine_init(pattern_t *patterns, song_t *song, lane_t *lanes, const sound_t *base)
{
    int p;
    for (p = 0; p < NPARTS; p++)
        prob[p] = 100;                                /* every step plays, until a lane says */
    bass303_init(&b303[0]);
    bass303_init(&b303[1]);
    stab_init(&stab);
    stab_init_pad(&pad);
    sub_init(&subv);
    fm_init(&fmv[0]);
    fm_init(&fmv[1]);
    for (p = 0; p < NPARTS; p++)
        syn_tag_isr[p] = 0;
    syn_tag_isr[PART_STAB] = SYN_TAG_STAB;
    syn_tag_isr[PART_PAD] = SYN_TAG_PAD;
    syn_tag_isr[PART_SUB] = SYN_TAG_SUB;
    fxbus_init(&fx, dly_buf, DLY_LEN);
    frz_req = frz_done = 0;
    master_init(&mst);
    seq_init(&seq, patterns);
    pc_pats = patterns;
    seq.song = song;
    motion_init(&mot, lanes);
    mot.base = mot_base;
    mot.apply = mot_apply;
    mot_base_snd = base;
    for (p = 0; p < NPARTS; p++) {
        int g;
        mix_level[p] = 1.0f;
        mix_rev[p] = mix_dly[p] = 0.0f;
        mix_pl[p] = mix_pr[p] = 1.0f;
        for (g = 0; g < GL_N; g++) {
            mix_glide[p][g].cur = -1.0f;
            mix_glide[p][g].tgt = 0.0f;
        }
    }
}
