/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X on the host: the whole app — UI, project, engine, sequencer, every DSP part — run
 * against a simulated FM-1 driven by a script. Audio goes to a WAV, the screen to PNGs,
 * the key / button lights to a text dump, MIDI out to a log. The device-only parts
 * (HAL, USB, OTA, flash driver) are replaced by plat.h implemented here.
 *
 *   x0x_host SCRIPT [OUTDIR]
 *
 * Script, one command per line (# comments):
 *   wait MS                      run the device for MS milliseconds
 *   press BTN | release BTN | tap BTN     (BTN: FX SEL ENV LFO EDIT GLO HOME SAVE ARP SEQ PLAY REC OCT- OCT+)
 *   key K down|up | tapkey K     (K: 0..26 = F3..G5, or w0..w15 white keys, b0..b10 black keys)
 *   slowtap K                    a 60 ms tap of key K whose release the UI sees 400 ms late (a long frame)
 *   turn ENC N [MS]              (ENC: SELECT ALGO PRESET K1 K2 K3 K4; N detents, signed, MS apart, 80 = slow)
 *   spin ENC N                   N detents at once (1 ms), exactly N (no knob acceleration)
 *   master N                     MASTER pot 0..4096
 *   param T V I VALUE            a sound pot (engine.h target, voice, index), as its knob would
 *   midi B0 B1 B2                incoming USB MIDI message (hex bytes)
 *   wav FILE | wavstop           start / stop recording the output
 *   click on|off                 a metronome in the recording only (not in the output the tests check): a beat's
 *                                click from the moment it plays, higher on a bar's first
 *   line PART SEED DENSITY ACCENT SLIDE [root NOTE] [scale NAME] [len N] [oct N]   PART's line on its pattern from
 *                                TB-3PO (PART: a name or 0-4; the three: 0-100). Without them: C minor, 64 steps, one
 *                                octave. NOTE: C..B, with an octave (A1) to move the line there; NAME: MIN PHRY HARM
 *                                MPEN DOR MAJ; len 1-64; oct 1-3 octaves. The octave it starts
 *                                in stays as the pattern had it unless NOTE gives one
 *   playsong [ROW]               PLAY on the SONG screen from row ROW (1); refused while playing or with no rows
 *   waitbars N [stop]            run to N bars after PLAY (or after the last waitbars), just short of the next one;
 *                                stop: and stop there, before the next bar's first step
 *   hold PART N1 N2 N3 N4        PART's line: four notes, each held 16 steps with ties (for a pad)
 *   -- a song's fields, as the panel sets them (docs/SONGS.md; PART: 303A 303B STAB SUB PAD, in the part's shown pattern) --
 *   pattern N                    show pattern N (1-32) on every part (stopped)
 *   steps PART "chart"           the part's steps from a step chart (C2 C2^ C2~ C2^~ - -~ . |); refused: nothing changes
 *   rate PART 1/16|1/16T|1/32|1/8T   |   transpose PART N (-24..24)   |   tempo BPM (20..275)
 *   songlen N                    the song's rows: 0 empties it (0..192)
 *   songrow K P1 P2 P3 P4 P5 PBAR [xR] [mute PART...]   row K (1-based; at most the next one): the six patterns (1-32),
 *                                R repeats (1-8), the parts muted
 *   pcmap PC PAT                 PC (0..127) plays pattern PAT (1-32), "-" nothing
 *   sound PART NAME VALUE        a sound param by its screen name (a number, or a switch's label); the part's voice, then
 *                                the mixer (LEVEL REV DLY PAN)
 *   sound STAB|PAD Engine NAME   its engine: Chord, or FM from a start (Bell Clang Pad Screech); the part's sound
 *                                becomes that engine's (give it before the part's other sound lines)
 *   fx NAME... VALUE             an FX param by the screen's name (REVERB DECAY, DELAY TIME, REV LOW CUT...; the end
 *                                of only one name will do: DECAY); VALUE 0..max or a switch's label (TAPE: DIGI is 0)
 *   mst NAME... VALUE            a master param (DRIVE COMP FILTER THRESH ... VOLUME): a song's 'master' statement
 *                                ('master N' is the MASTER pot). Both as the knob sets them: COMP sets THRESH RATIO MAKEUP
 *   dumpfx | fxinfo [fx|master NAME...]   the fx and mst commands that give every FX and master param as it is now /
 *                                each param's section, name, max, labels, value and readout (tab-separated; a name
 *                                refused prints "?" and why)
 *   dumpline PART | dumpsound PART | dumpsong   the line / sound / tempo, song and PC map as the commands above
 *   load N                       the overload guard sees every block cost N% (-1: as measured)
 *   peakreset                    restart the output peak (expect peak_db_min / peak_db_max)
 *   shot FILE.png                save the screen
 *   leds                         print the lit buttons and keys
 *   expect WHAT VALUE            check state (playing, pattern, cue, view-part, pcmapN, ...): exit 1 on mismatch;
 *                                VALUE "<N" / ">N" is a bound
 *   reboot                       save nothing; re-run boot from the simulated flash (persistence test)
 *   magic HEX                    the project's magic from here on (a save then writes it: a project of
 *                                another format)
 *   lane T V I S VALUE           set step S of the motion lane on sound pot T V I (in the part's
 *                                current pattern) to VALUE, making the lane if need be
 *   lanefill T V I A B           every step of that lane: A on the even ones, B on the odd
 *   midiclear                    forget the CCs sent (expect ccCH.N, ccouts, ccblockmax, notedrops)
 *   midirate N                   the computer takes N MIDI packets a second (0: as fast as they come)
 *   pctdamage                    a byte of the saved PC map changed (it follows the packed stream: its CRC fails)
 *   snapline B                   remember 303 B's line on the pattern shown (expect linechgB: 1 = it changed since)
 *   fillrandom SEED [PARTS]      every pattern's steps at random, on its first PARTS parts (2: the 303s)
 *   fillgen SEED                 a set as played: every part of every pattern a 16-step TB-3PO line, two lanes
 *                                a pattern (a 303's cutoff sweep, the delay's feedback), a 64-bar song
 *   projimg FILE                 a project as the FM-1 holds it in RAM (fm1_debug peek of proj): saved
 *                                to the simulated flash and booted, as if it had been made here
 *   backup FILE                  a backup over USB (firmware/src/backup.c's image: the six project objects) written
 *                                to FILE (in OUTDIR), as tools/x0x_backup.py writes it (stopped: the unsaved saved
 *                                first)
 *   restore FILE                 a backup (FILE in OUTDIR, or a path with a /) put back as the device does once SEL
 *                                answers RESTORE FROM USB?: checked whole first; refused while playing (STOP FIRST)
 *                                or when damaged: nothing changes (expect restore_rc: 0, 10 playing, else damaged)
 *   backup_damage FILE [head]    a byte of a backup file changed (its middle; head: made Polly's, CRCs right)
 *   listen                       a screen reader listens (announce.c's HELLO, again every 2 s); each SAY is printed
 *                                ("said: ..."; "said!:" cuts off what was being said)
 *   where                        the reader asks for the whole screen
 *   said TEXT                    some SAY since the last "said" (or "listen") has TEXT in it: else a failure
 *   said_none                    nothing said since the last check (no reader: nothing is sent)
 */
#define X0X_HOST 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#ifdef __APPLE__
#include <libproc.h>
#include <unistd.h>
#endif
#define __attribute__(x)

/* ------------------------------------------------------------ screen --- */
static uint16_t fb[240 * 240];          /* RGB565, byte-swapped as the panel takes it (gfx.c) */
static void lcd_sync(void) {}
static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c)
{
    uint32_t i, j;
    uint16_t sc = (uint16_t)(((c >> 8) & 0xFFu) | ((c & 0xFFu) << 8));
    for (j = y; j < y + h && j < 240u; j++)
        for (i = x; i < x + w && i < 240u; i++)
            fb[j * 240u + i] = sc;
}
static uint32_t blits;
static void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *px)
{
    uint32_t i, j;
    blits++;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            if (x + i < 240u && y + j < 240u)
                fb[(y + j) * 240u + x + i] = px[j * w + i];
}
#include "../firmware/src/gfx.c"

/* ---------------------------------------------------------- platform --- */
#include "../firmware/src/app/plat.h"

static uint32_t now_ms, held_btn, held_keys, master = 2048;
static int32_t enc_acc[NE];
static uint32_t lit_btn, lit_keys, dim_keys;

uint32_t plat_ms(void) { return now_ms; }
uint32_t plat_buttons(void) { return held_btn; }
uint32_t plat_keys(void) { return held_keys; }
static uint32_t key_dn[NKEYS], key_len[NKEYS];   /* the keys' press and release times, as the FM-1's scan stamps them */
static void set_keys(uint32_t keys)
{
    uint32_t ch = keys ^ held_keys;
    for (int k = 0; k < NKEYS; k++)
        if (ch >> k & 1u) {
            if (keys >> k & 1u)
                key_dn[k] = now_ms;
            else
                key_len[k] = now_ms - key_dn[k];
        }
    held_keys = keys;
}
uint32_t plat_key_tap_ms(int k)
{
    if (k < 0 || k >= NKEYS)
        return 0xFFFFu;
    return held_keys >> k & 1u ? now_ms - key_dn[k] : key_len[k];
}
int32_t plat_enc(int role)
{
    int32_t v = enc_acc[role];
    enc_acc[role] = 0;
    return v;
}
uint32_t plat_master(void) { return master; }
int plat_battery(void) { return 3; }    /* the simulator: a full battery */
void plat_leds(uint32_t b, uint32_t k)
{
    lit_btn = b;
    lit_keys = k;
}
static int glow_on = 1;                 /* the device's button glow (plat_glow); the lights printed are the bright ones */
void plat_glow(int on) { glow_on = on; }
void plat_play_red(int red) { (void)red; }
void plat_keys_dim(uint32_t k) { dim_keys = k; }      /* dim keys: "o" in the leds print */      /* the device's PLAY colour: green, red while recording */

#define MQ 256
static uint32_t min_q[MQ], mi_w, mi_r;
static FILE *midi_log;
int plat_midi_in(uint32_t *pkt)
{
    if (mi_r == mi_w)
        return 0;
    *pkt = min_q[mi_r++ % MQ];
    return 1;
}
static uint32_t midi_out_count, clock_out_count, note_ons;
/* the out queue, as usb.c's (64 packets): "midirate N" lets the computer take N packets a second (0: all of it,
 * every millisecond); what does not fit is dropped and counted (expect notedrops) */
#define HOST_MOQ 64
static uint32_t host_moq, midi_rate, midi_rate_acc, note_drops, cc_drops;
static int16_t cc_last[16][128];                     /* the last value of each CC sent, -1 none (expect ccCH.N) */
static uint32_t cc_outs, cc_block, cc_block_max;     /* CCs sent; in the block rendering now; the most in one */
static void cc_last_clear(void)
{
    int c, n;
    for (c = 0; c < 16; c++)
        for (n = 0; n < 128; n++)
            cc_last[c][n] = -1;
    cc_outs = cc_block_max = note_drops = cc_drops = 0;
}
int plat_midi_out_room(void) { return HOST_MOQ - (int)host_moq; }
void plat_midi_out_main(uint32_t pkt) { plat_midi_out(pkt); }
void plat_midi_out(uint32_t pkt)
{
    uint32_t st = (pkt >> 8) & 0xFF;
    if (host_moq >= HOST_MOQ) {
        if ((st & 0xF0) == 0x90 || (st & 0xF0) == 0x80)
            note_drops++;
        else if ((st & 0xF0) == 0xB0)
            cc_drops++;
        return;
    }
    host_moq++;
    if ((st & 0xF0) == 0xB0) {
        cc_last[st & 15][(pkt >> 16) & 0x7F] = (int16_t)((pkt >> 24) & 0x7F);
        cc_outs++;
        cc_block++;
    }
    midi_out_count++;
    if ((((pkt >> 8) & 0xF0) == 0x90) && ((pkt >> 24) & 0x7F))
        note_ons++;                                  /* the notes the sequence sent (expect noteons) */
    if (((pkt >> 8) & 0xFF) == 0xF8)
        clock_out_count++;
    else if (midi_log)
        fprintf(midi_log, "%u ms: %02X %02X %02X\n", now_ms, (pkt >> 8) & 0xFF, (pkt >> 16) & 0xFF, (pkt >> 24) & 0xFF);
}

/* flash: one buffer per object and the one before (storage.c's A/B copies), kept across a simulated
 * reboot; "tearsave N": the next save stops after N more object writes (a power cut mid-save) */
static uint8_t store[OBJ_NOBJ][PLAT_STORE_MAX], store_prev[OBJ_NOBJ][PLAT_STORE_MAX];
static int store_len[OBJ_NOBJ] = {-1, -1, -1, -1, -1, -1, -1}, store_prev_len[OBJ_NOBJ] = {-1, -1, -1, -1, -1, -1, -1};
static uint32_t store_writes;
static int store_tear = -1;                          /* object writes left before the cut; -1 none */
int plat_store_load(uint32_t obj, void *dst, uint32_t max)
{
    int n = store_len[obj];
    if (obj >= OBJ_NOBJ || n < 0)
        return -1;
    if ((uint32_t)n > max)
        n = (int)max;
    memcpy(dst, store[obj], (size_t)n);
    return n;
}
int plat_store_save(uint32_t obj, const void *src, uint32_t len)
{
    if (obj >= OBJ_NOBJ || len > PLAT_STORE_MAX)
        return -1;
    if (store_tear == 0)
        return -1;                                   /* the power is off: nothing more is written */
    if (store_tear > 0)
        store_tear--;
    memcpy(store_prev[obj], store[obj], PLAT_STORE_MAX);
    store_prev_len[obj] = store_len[obj];
    memcpy(store[obj], src, len);
    store_len[obj] = (int)len;
    store_writes++;
    return 0;
}
int plat_store_load_prev(uint32_t obj, void *dst, uint32_t max)
{
    int n = obj < OBJ_NOBJ ? store_prev_len[obj] : -1;
    if (n < 0)
        return -1;
    if ((uint32_t)n > max)
        n = (int)max;
    memcpy(dst, store_prev[obj], (size_t)n);
    return n;
}

static uint32_t cpu_pct, cpu_peak;
static int load_force = -1;                      /* script "load N": the guard sees N%, -1 measured */
/* the second core, simulated: a job runs at once, in order (the split path, the same sums) */
static int cpu2_on;
int plat_cpu2_set(int on) { cpu2_on = on; return 0; }
int plat_cpu2_on(void) { return cpu2_on; }
int plat_cpu2_run(void (*fn)(uint32_t), uint32_t arg)
{
    if (!cpu2_on)
        return 0;
    fn(arg);
    return 1;
}
int plat_cpu2_wait(void) { return 0; }
int plat_cpu2_gave_up(void) { return 0; }
uint32_t plat_cpu2_bad(void) { return 0; }
int plat_cpu2_barred(void) { return 0; }
int plat_vdc14_mv(void) { return 1600; }
int plat_sysvdd_mv(void) { return 1380; }
static int host_crash;                            /* "fakecrash": PERF shows a crash record */
int plat_last_crash(uint32_t v[5])
{
    static const uint32_t r[5] = {1, 0x03000470u, 0, 0x00001000u, 0x02007D80u};   /* fm1-x0x#21's first */
    for (int i = 0; i < 5; i++)
        v[i] = r[i];
    return host_crash;
}
uint32_t plat_cpu_pct(void) { return cpu_pct; }
uint32_t plat_xruns(void) { return 0; }
/* performance: no CPU counter here: the "cycles" are nanoseconds (plat_cycles_hz) */
static uint64_t host_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
void plat_perf_init(void) {}
uint32_t plat_cycles(void) { return (uint32_t)host_ns(); }
uint32_t plat_cycles_hz(void) { return 1000000000u; }
int plat_cycles_cpu(void) { return 0; }
uint32_t plat_ticks24(void) { return (uint32_t)(host_ns() * 24u / 1000u); }
uint32_t plat_irq_stack_used(void) { return 0; }
uint32_t plat_irq_stack_size(void) { return 0; }
uint32_t plat_c1_stack_used(void) { return 0; }
uint32_t plat_c1_stack_size(void) { return 0; }
uint32_t plat_cpu_peak_pct(void)
{
    uint32_t p = cpu_peak;
    cpu_peak = 0;
    return p;
}
int plat_stalls(uint32_t s[3]) { (void)s; return -1; }
void plat_stalls_enable(int on) { (void)on; }

/* -------------------------------------------------------------- app --- */
#include "../firmware/src/app/x0x.h"
#define ANN_NAME "X0X " X0X_VERSION
#include "ann_words.h"                                  /* the words file's link (tools/gen_words.py) */
#include "../firmware/src/announce.c"
/* what the reader is told: the last SAY (expect said), every one to stdout with "said:" (listen) */
static char said_last[ANN_MAX + 1], said_log[16384];   /* said_log: every SAY since the last "said" check */
static uint32_t said_count, said_len;
static int said_print = 1, sim_listen;
static FILE *said_log_f;                                /* X0X_SAID_LOG=FILE: every SAY, for fm1-reader's audit */
#ifdef X0X_WEB
static void web_said(const uint8_t *p, uint32_t n);
#endif
static int ann_wire_send(const uint8_t *p, uint32_t n)
{
#ifdef X0X_WEB
    web_said(p, n);
#endif
    if (n >= 7u && p[4] == ANN_SAY) {
        uint32_t i, k = 0;
        for (i = 6; i + 1u < n && k < ANN_MAX; i++)
            said_last[k++] = (char)p[i];
        said_last[k] = 0;
        said_count++;
        if (said_len + k + 2u < sizeof said_log) {
            memcpy(said_log + said_len, said_last, k);
            said_len += k;
            said_log[said_len++] = '\n';
            said_log[said_len] = 0;
        }
#ifndef X0X_WEB
        if (said_print)
            printf("said%s: %s\n", (p[5] & ANN_NOW) ? "!" : "", said_last);
        if (said_log_f)
            fprintf(said_log_f, "%s\t%s\n", (p[5] & ANN_KEEP) ? "WARN" : "MSG", said_last);
#endif
    }
    return 0;
}
#include "../firmware/src/app/project.c"
#include "../firmware/src/app/ui.c"

/* ---------------------------------------------------------- outputs --- */
static void png_write(const char *path)
{
    /* RGB PNG with stored (uncompressed) deflate blocks: no zlib needed */
    static uint8_t raw[240 * (1 + 240 * 3)];
    FILE *f = fopen(path, "wb");
    uint32_t crc_t[256], i, j, k, n = 0, a = 1, b = 0, pos, len = sizeof raw;
    uint8_t hdr[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        return;
    }
    for (i = 0; i < 256; i++) {
        uint32_t c = i;
        for (k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_t[i] = c;
    }
    for (j = 0; j < 240; j++) {
        raw[n++] = 0;
        for (i = 0; i < 240; i++) {
            uint16_t p = fb[j * 240 + i];
            p = (uint16_t)((p >> 8) | (p << 8));
            raw[n++] = (uint8_t)(((p >> 11) & 31) * 255 / 31);
            raw[n++] = (uint8_t)(((p >> 5) & 63) * 255 / 63);
            raw[n++] = (uint8_t)((p & 31) * 255 / 31);
        }
    }
    for (i = 0; i < len; i++) {
        a = (a + raw[i]) % 65521;
        b = (b + a) % 65521;
    }
#define PUT32(v) do { uint8_t q_[4] = {(uint8_t)((v) >> 24), (uint8_t)((v) >> 16), (uint8_t)((v) >> 8), (uint8_t)(v)}; fwrite(q_, 1, 4, f); } while (0)
    fwrite(hdr, 1, 8, f);
    {
        uint8_t ih[17] = {'I', 'H', 'D', 'R', 0, 0, 0, 240, 0, 0, 0, 240, 8, 2, 0, 0, 0};
        uint32_t c = 0xFFFFFFFFu;
        PUT32(13u);
        fwrite(ih, 1, 17, f);
        for (i = 0; i < 17; i++)
            c = crc_t[(c ^ ih[i]) & 255] ^ (c >> 8);
        PUT32(~c);
    }
    {
        uint32_t nblk = (len + 65534) / 65535, zlen = 2 + len + nblk * 5 + 4, c = 0xFFFFFFFFu;
        uint8_t *z = malloc(zlen + 4), *q = z;
        memcpy(q, "IDAT", 4);
        q += 4;
        *q++ = 0x78;
        *q++ = 0x01;
        for (pos = 0; pos < len;) {
            uint32_t m = len - pos > 65535 ? 65535 : len - pos;
            *q++ = pos + m >= len ? 1 : 0;
            *q++ = (uint8_t)m;
            *q++ = (uint8_t)(m >> 8);
            *q++ = (uint8_t)~m;
            *q++ = (uint8_t)(~m >> 8);
            memcpy(q, raw + pos, m);
            q += m;
            pos += m;
        }
        *q++ = (uint8_t)(b >> 8);
        *q++ = (uint8_t)b;
        *q++ = (uint8_t)(a >> 8);
        *q++ = (uint8_t)a;
        PUT32(zlen);
        fwrite(z, 1, zlen + 4, f);
        for (i = 0; i < zlen + 4; i++)
            c = crc_t[(c ^ z[i]) & 255] ^ (c >> 8);
        PUT32(~c);
        free(z);
    }
    {
        uint8_t ie[4] = {'I', 'E', 'N', 'D'};
        uint32_t c = 0xFFFFFFFFu;
        PUT32(0u);
        fwrite(ie, 1, 4, f);
        for (i = 0; i < 4; i++)
            c = crc_t[(c ^ ie[i]) & 255] ^ (c >> 8);
        PUT32(~c);
    }
    fclose(f);
}

static FILE *wav;
static uint32_t wav_frames;
static float peak_out;
static void wav_open(const char *path)
{
    static const uint8_t h[44] = {0};
    wav = fopen(path, "wb");
    if (wav)
        fwrite(h, 1, 44, wav);
    wav_frames = 0;
}
static void wav_close(void)
{
    uint32_t bytes = wav_frames * 4, v;
    if (!wav)
        return;
    fseek(wav, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, wav);
    v = 36 + bytes;
    fwrite(&v, 4, 1, wav);
    fwrite("WAVEfmt ", 1, 8, wav);
    v = 16;
    fwrite(&v, 4, 1, wav);
    {
        uint16_t fmt[2] = {1, 2};
        uint32_t r[2] = {44100, 44100 * 4};
        uint16_t al[2] = {4, 16};
        fwrite(fmt, 2, 2, wav);
        fwrite(r, 4, 2, wav);
        fwrite(al, 2, 2, wav);
    }
    fwrite("data", 1, 4, wav);
    fwrite(&bytes, 4, 1, wav);
    fclose(wav);
    wav = 0;
}

/* --------------------------------------------------------- the device --- */
static double audio_due_ms;
static uint32_t ui_due;
static double render_ns_total, render_budget_ns_total;
/* instructions the kernel counted in engine_render (Felucca's tests/regress.c measure: the same
 * on every run, unlike wall time): per sample overall, and the worst block */
static uint64_t ins_total, ins_frames, ins_block_max;
/* the engine's stage timing (eng_prof, in plat_cycles() units: here nanoseconds), summed per block
 * while playing; printed with X0X_PROFILE=1 in the environment */
static uint64_t prof_tot[ENG_PROF_N], prof_c2;  /* and the second core's own work, 24 MHz ticks */
static uint64_t instr_now(void)
{
#ifdef __APPLE__
    struct rusage_info_v4 ri;
    if (!proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&ri))
        return ri.ri_instructions;
#endif
    return 0;
}

#include <time.h>
static double now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

static void boot(void)
{
    engine_init(proj.pat, &proj.arr.song, proj.arr.lane, &proj.sound);
    project_load();
    engine_apply_sound(&proj.sound);
    seq.bpm = (float)proj.set.bpm_x10 / 10.0f;
    project_apply_io();                             /* clock and notes out, the MIDI channels, the output */
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui_init();
}

/* "click on": a metronome mixed into the recording, from the sample the transport starts on */
static int click_on;
static uint32_t click_pos;
static int click_was_playing;
static double bar_mark_ms;                           /* waitbars counts from here: the transport's first block */
static float click_sample(void)
{
    const uint32_t beat = (uint32_t)(44100.0f * 60.0f / seq_tempo(&seq) + 0.5f), at = click_pos % beat;
    const float f = (click_pos / beat) % 4u ? 1500.0f : 2200.0f;
    click_pos++;
    return at < 1200u ? 0.28f * expf(-(float)at / 220.0f) * sinf(6.2831853f * f * (float)at / 44100.0f) : 0.0f;
}

static void run_ms(uint32_t ms)
{
    static int32_t blk[512];
    uint32_t i;
    for (i = 0; i < ms; i++) {
        now_ms++;
        while (audio_due_ms <= (double)now_ms) {      /* 256-frame half buffers, as the I2S DMA */
            double t0 = now_ns(), dt;
            uint32_t k;
            uint64_t i0 = instr_now(), di;
            uint32_t pr0[ENG_PROF_N], c20 = engine_c2_busy();
            for (k = 0; k < ENG_PROF_N; k++)
                pr0[k] = eng_prof[k];
            cc_block = 0;
            engine_render(blk, 256);
            if (cc_block > cc_block_max)
                cc_block_max = cc_block;
            engine_volume(blk, 256);
            if (seq.playing && !click_was_playing)       /* its first step is at this block's start */
                click_pos = 0, bar_mark_ms = audio_due_ms;
            click_was_playing = seq.playing;
#ifdef X0X_WEB
            web_audio(blk, 256);                         /* the browser build: to the AudioWorklet */
#endif
            di = instr_now() - i0;
            dt = now_ns() - t0;
            if (seq.playing) {                           /* the cost that matters: while it plays */
                for (k = 0; k < ENG_PROF_N; k++)
                    prof_tot[k] += (uint32_t)(eng_prof[k] - pr0[k]);
                prof_c2 += (uint32_t)(engine_c2_busy() - c20);
                ins_total += di;
                ins_frames += 256;
                if (di > ins_block_max)
                    ins_block_max = di;
            }
            render_ns_total += dt;
            render_budget_ns_total += 256.0 * 1e9 / 44100.0;
            cpu_pct = (uint32_t)(100.0 * dt / (256.0 * 1e9 / 44100.0));
            if (cpu_pct > cpu_peak)
                cpu_peak = cpu_pct;
#ifdef X0X_WEB
            engine_load(load_force >= 0 ? (uint32_t)load_force : 0u, 256);   /* a browser's timing is not the FM-1's */
#else
            engine_load(load_force >= 0 ? (uint32_t)load_force : cpu_pct, 256);
#endif
            for (k = 0; k < 256; k++) {
                float l = (float)blk[2 * k] / 8388608.0f, r = (float)blk[2 * k + 1] / 8388608.0f;
                int16_t s[2];
                if (fabsf(l) > peak_out)
                    peak_out = fabsf(l);
                if (fabsf(r) > peak_out)
                    peak_out = fabsf(r);
                s[0] = (int16_t)(l * 32767.0f);
                s[1] = (int16_t)(r * 32767.0f);
                if (wav && click_on && seq.playing) {
                    float c = click_sample() * 32767.0f;
                    int j;
                    for (j = 0; j < 2; j++) {
                        float v = (float)s[j] + c;
                        s[j] = (int16_t)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
                    }
                }
                if (wav) {
                    fwrite(s, 2, 2, wav);
                    wav_frames++;
                }
            }
            audio_due_ms += 256.0 * 1000.0 / 44100.0;
        }
        if (!midi_rate)                                  /* the computer took what was sent */
            host_moq = 0;
        else
            for (midi_rate_acc += midi_rate; midi_rate_acc >= 1000u; midi_rate_acc -= 1000u)
                host_moq -= host_moq > 0;
        if (sim_listen && now_ms % 2000u == 0) {        /* the reader's HELLO, as web/reader sends it */
            static const uint8_t HELLO[] = {ANN_H0, ANN_H1, ANN_H2, ANN_HELLO, ANN_VER};
            ann_frame(HELLO, sizeof HELLO, now_ms);
        }
        if (now_ms >= ui_due) {
            ui_due = now_ms + 16;
            ui_frame();
        } else {
            ui_input_only();
        }
    }
}

/* ---------------------------------------------------------- script --- */
static const char *const BTN_N[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                      "PLAY", "REC", "OCT-", "OCT+"};
static const char *const ENC_N[NE] = {"SELECT", "ALGO", "PRESET", "K1", "K2", "K3", "K4"};
static const int WHITE_K[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const int BLACK_K[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};

static int find_name(const char *const *t, int n, const char *s)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(t[i], s))
            return i;
    return -1;
}

static int key_of(const char *s)
{
    if (s[0] == 'w')
        return WHITE_K[atoi(s + 1) & 15];
    if (s[0] == 'b')
        return BLACK_K[atoi(s + 1) % 11];
    return atoi(s);
}

static bpart_t line_snap[NPARTS];                 /* "snapline" */
extern uint32_t eng_host_played;                 /* engine.c */
extern int eng_host_pot(int p, int i);
static pattern_t pat_snap[NPAT];                  /* "snapproj": the patterns, for "expect projsame" */
/* ------------------------------------------- backup / restore over USB --- */
/* backup.c's image, made and taken from the simulated store (the device's side and its safety: tests/backup_test.c) */
static int restore_rc = -1;
static uint32_t sim_crc32(uint32_t c, const uint8_t *p, size_t n)
{
    c = ~c;
    while (n--) {
        int k;
        c ^= *p++;
        for (k = 0; k < 8; k++)
            c = c & 1u ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    }
    return ~c;
}
static void sim_wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }
static uint32_t sim_rd32(const uint8_t *p) { return p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static const uint8_t SIM_OBJ[6] = {OBJ_SET, OBJ_SOUND, OBJ_PAT0, OBJ_PAT1, OBJ_SONG, OBJ_MOTION};
static uint8_t sim_img[16 + 6 * (8 + PLAT_STORE_MAX) + 4];
static int sim_backup(const char *path)
{
    size_t n = 16;
    FILE *f;
    int i;
    if (!seq.playing)
        ui_flush();
    memcpy(sim_img, "2X0B", 4);
    sim_img[4] = 1, sim_img[5] = 0, sim_img[6] = 6, sim_img[7] = 0;
    sim_wr32(sim_img + 8, (uint32_t)ui_dirty());
    sim_wr32(sim_img + 12, sim_crc32(0, sim_img, 12));
    for (i = 0; i < 6; i++) {
        uint32_t o = SIM_OBJ[i], len = store_len[o] > 0 ? (uint32_t)store_len[o] : 0;
        uint8_t *r = sim_img + n;
        r[0] = (uint8_t)o, r[1] = 0, r[2] = (uint8_t)len, r[3] = (uint8_t)(len >> 8);
        memcpy(r + 8, store[o], len);
        sim_wr32(r + 4, sim_crc32(0, r + 8, len));
        n += 8 + len;
    }
    sim_wr32(sim_img + n, sim_crc32(0, sim_img, n));
    n += 4;
    if (!(f = fopen(path, "wb")))
        return -1;
    fwrite(sim_img, 1, n, f);
    fclose(f);
    return 0;
}
static int sim_restore(const char *path)
{
    size_t n, pos = 16;
    FILE *f = fopen(path, "rb");
    int i;
    if (!f)
        return 1;
    n = fread(sim_img, 1, sizeof sim_img, f);
    fclose(f);
    if (seq.playing || seq.req_stop)
        return 10;                                /* STOP FIRST */
    if (n < 16 + 6 * 8 + 4 || memcmp(sim_img, "2X0B", 4) || sim_img[4] != 1 || sim_img[5] || sim_img[6] != 6 ||
        sim_img[7] || sim_rd32(sim_img + 12) != sim_crc32(0, sim_img, 12))
        return 3;
    for (i = 0; i < 6; i++) {                     /* all checked before anything changes */
        const uint8_t *r = sim_img + pos;
        uint32_t len = r[2] | r[3] << 8;
        if (pos + 8 + len + 4 > n || r[0] != SIM_OBJ[i] || r[1] || len > PLAT_STORE_MAX)
            return 4;
        if (sim_rd32(r + 4) != sim_crc32(0, r + 8, len))
            return 5;
        pos += 8 + len;
    }
    if (pos + 4 != n || sim_rd32(sim_img + pos) != sim_crc32(0, sim_img, pos))
        return 6;
    pos = 16;
    for (i = 0; i < 6; i++) {
        const uint8_t *r = sim_img + pos;
        uint32_t o = SIM_OBJ[i], len = r[2] | r[3] << 8;
        memcpy(store_prev[o], store[o], PLAT_STORE_MAX);   /* (the copy before: the project as it was) */
        store_prev_len[o] = store_len[o];
        memcpy(store[o], r + 8, len);
        store_len[o] = len ? (int)len : -1;       /* (an empty object: none, as storage.c's st_load) */
        pos += 8 + len;
    }
    app_restored();
    return 0;
}

static int expect(const char *what, const char *val)
{
    int got;
    if (!strcmp(what, "playing"))
        got = seq.playing;
    else if (!strcmp(what, "restore_rc"))          /* the last restore: 0 done, 10 playing (STOP FIRST), else refused */
        got = restore_rc;
    else if (!strcmp(what, "dirty"))
        got = ui_dirty();
    else if (!strcmp(what, "pattern"))
        got = seq.ppat[TRK_BAR] + 1;
    else if (!strcmp(what, "cue"))
        got = seq_cue_of(&seq, TRK_BAR) + 1;
    else if (!strncmp(what, "ppat", 4))            /* ppatP: part P's pattern, 1-based */
        got = atoi(what + 4) < NTRACKS ? seq.ppat[atoi(what + 4)] + 1 : -1;   /* ppatT: the parts, then the bar */
    else if (!strcmp(what, "dlwb"))                /* ping-pong: an echo's share on the other side, x 1000 */
        got = (int)(engine_fx_dl_wb() * 1000.0f + 0.5f);
    else if (!strcmp(what, "dlping"))              /* ping-pong on (PING WIDTH above 0) */
        got = engine_fx_dl_ping();
    else if (!strcmp(what, "perftest"))            /* -1 idle, 0..3 running, 4 done */
        got = perf.test;
    else if (!strncmp(what, "synpots", 7))         /* synpotsP: how many T_SYN pots part P's tables give */
        got = engine_nparams(T_SYN, atoi(what + 7) % NPARTS);
    else if (!strncmp(what, "perfres", 7))         /* perfresK: scenario K's share of the CPU x 10 */
        got = perf.res_load[atoi(what + 7) % PT_NTEST];
    else if (!strncmp(what, "perfc2", 6))          /* perfc2K: scenario K's second-core share x 10 */
        got = perf.res_c2[atoi(what + 6) % PT_NTEST];
    else if (!strncmp(what, "linechg", 7)) {       /* linechgB: 303 B's steps differ from snapline B */
        int b = atoi(what + 7) % NPARTS;
        got = memcmp(cur_pat()->part[b].step, line_snap[b].step, sizeof line_snap[b].step) != 0;
    } else if (!strcmp(what, "freeze"))              /* the reverb's FREEZE: 1 held */
        got = engine_freeze_on();
    else if (!strncmp(what, "kbdheld", 7) &&        /* 1: the keyboard holds a note on the part shown; kbdheldP: on part P */
             (!what[7] || (what[7] >= '0' && what[7] < '0' + NPARTS && !what[8])))
        got = kbd_held_note[what[7] ? what[7] - '0' : bidx()] != 0;
    else if (!strcmp(what, "guard"))               /* the overload guard: 1 engaged */
        got = engine_guard_active();
    else if (!strcmp(what, "guardcount"))
        got = (int)eng_guard_count;
    else if (!strcmp(what, "patptr"))              /* 1: the sequencer plays the project's patterns */
        got = seq.pat == proj.pat;
    else if (!strcmp(what, "songon"))
        got = seq.song_on;
    else if (!strcmp(what, "songlen"))
        got = proj.arr.song.len;
    else if (!strcmp(what, "songpos"))
        got = seq.song_pos + 1;
    else if (!strncmp(what, "songbar", 7)) {       /* songbarK.P: bar K (1-based) track P's pattern, 1-based; P 6 = mutes */
        int k, q;
        sscanf(what, "songbar%d.%d", &k, &q);
        got = q < NTRACKS ? proj.arr.song.bar[k - 1].pat[q] + 1 : proj.arr.song.bar[k - 1].mute;
    } else if (!strcmp(what, "lanes"))
        got = motion_count(proj.arr.lane);
    else if (!strncmp(what, "motion", 6)) {        /* motionT.V.I: what that knob's lane plays now (-1 none) */
        int t, v, i, part;
        sscanf(what, "motion%d.%d.%d", &t, &v, &i);
        part = engine_motion_part(t, v);
        got = engine_motion_value(motion_find(proj.arr.lane, seq.ppat[part], part, t, v, i));
    } else if (!strncmp(what, "laneval", 7)) {     /* lanevalT.V.I.S: the lane's value on step S (255 none, -1 no lane) */
        int t, v, i, st, part, k;
        sscanf(what, "laneval%d.%d.%d.%d", &t, &v, &i, &st);
        part = engine_motion_part(t, v);
        k = motion_find(proj.arr.lane, seq.ppat[part], part, t, v, i);
        got = k < 0 ? -1 : proj.arr.lane[k].val[st];
        if (k >= 0 && getenv("X0X_LANEDUMP")) {
            int j;
            for (j = 0; j < 16; j++)
                printf(" %d", proj.arr.lane[k].val[j]);
            printf("  (lane %d)\n", k);
        }
    }
    else if (!strncmp(what, "playhead", 8))        /* playheadT: track T's step (1-based) */
        got = eng_step[atoi(what + 8)] + 1;
    else if (!strcmp(what, "mempct"))
        got = project_mem_pct();
    else if (!strcmp(what, "part"))
        got = ui.part;
    else if (!strcmp(what, "help"))                 /* the help card's button + 1, 0 none */
        got = ui.help;
    else if (!strcmp(what, "helpfits"))
        got = help_fits();
    else if (!strncmp(what, "pot", 3) && what[3] >= '0' && what[3] < '0' + NBASS && what[4] == '.')
        got = eng_host_pot(what[3] - '0', atoi(what + 5));   /* potP.I: what 303 P plays pot I with (not the knob's own) */
    else if (!strcmp(what, "played"))              /* sequenced 303 notes that sounded (a step's chance) */
        got = (int)eng_host_played;
    else if (!strcmp(what, "noteskew"))            /* MIDI note-ons past the 303 notes that sounded */
        got = (int)note_ons - (int)eng_host_played;
    else if (!strcmp(what, "rec"))
        got = ui.rec;
    else if (!strcmp(what, "listsel"))             /* the open list's selected row, -1 no list */
        got = ui.overlay == O_LIST ? ui.list_sel : -1;
    else if (!strncmp(what, "knobdef", 7)) {        /* knobdefK: knob K (1-4) on this page at its power-on value */
        pref_t r = pg.r[cur_page()][(atoi(what + 7) - 1) & 3];
        const x0x_param_t *d = pref_desc(r);
        got = d && pref_get(r) == d->def;
    } else if (!strcmp(what, "projsame"))           /* 1: the patterns are as at the last snapproj */
        got = memcmp(proj.pat, pat_snap, sizeof pat_snap) == 0;
    else if (!strcmp(what, "view"))
        got = ui.view;
    else if (!strcmp(what, "tempo"))
        got = (int)(seq.bpm + 0.5f);
    else if (!strcmp(what, "clocks_out"))
        got = (int)clock_out_count;
    else if (!strcmp(what, "noteons"))
        got = (int)note_ons;
    else if (!strcmp(what, "notedrops"))           /* note packets the full out queue dropped */
        got = (int)note_drops;
    else if (!strcmp(what, "ccouts"))              /* CCs sent since the start (or midiclear) */
        got = (int)cc_outs;
    else if (!strcmp(what, "ccblockmax"))          /* the most CCs one audio block sent */
        got = (int)cc_block_max;
    else if (!strncmp(what, "cc", 2) && what[2] >= '0' && what[2] <= '9') {   /* ccCH.N: the last value of CC N
                                                                                * sent on channel CH (1-16), -1 none */
        int c = 1, n = 0;
        sscanf(what, "cc%d.%d", &c, &n);
        got = cc_last[(c - 1) & 15][n & 127];
    } else if (!strcmp(what, "ccoutset"))          /* GLO's CC OUT: 0 OFF, 1 KNOBS, 2 ALL */
        got = proj.set.cc_out;
    else if (!strcmp(what, "mixchset"))            /* MIX MIDI CH as saved: 0 the default (1), 1-16, 17 OFF */
        got = proj.set.mix_ch;
    else if (!strcmp(what, "clkoutset"))           /* CLOCK OUT as saved */
        got = proj.set.clk_out;
    else if (!strcmp(what, "midichset"))           /* 303 A's MIDI channel as saved: 0 the default, 1-16, 17 OFF */
        got = proj.set.midi_ch[0];
    else if (!strcmp(what, "pcch"))                /* PC IN CH as saved: 0 OFF, 1-16 */
        got = proj.set.pc_ch;
    else if (!strcmp(what, "pcmapped"))            /* PCs the map gives a pattern */
        for (int i = got = 0; i < NPC; i++)
            got += proj.pc_map[i] != 0;
    else if (!strncmp(what, "pcmap", 5))           /* pcmapN: what PC N plays, 0 nothing, 1-32 the pattern */
        got = proj.pc_map[atoi(what + 5) % NPC];
    else if (!strcmp(what, "pcsel"))               /* the PC MAP's PC shown */
        got = pc_sel;
    else if (!strcmp(what, "chain"))                /* 1: a chain of patterns is set */
        got = seq.chain_a != seq.chain_b;
    else if (!strcmp(what, "pbank"))               /* HOME's bank of patterns: 0 = 1-16, 1 = 17-32 */
        got = ui.pbank;
    else if (!strcmp(what, "store_writes"))
        got = (int)store_writes;
    else if (!strcmp(what, "peak_db_max")) {
        double db = 20.0 * log10(peak_out > 1e-9f ? peak_out : 1e-9f);
        if (db > atof(val)) {
            printf("FAIL expect peak <= %s dBFS, got %.1f\n", val, db);
            return 1;
        }
        printf("  ok peak %.1f dBFS\n", db);
        return 0;
    } else if (!strcmp(what, "peak_db_min")) {
        double db = 20.0 * log10(peak_out > 1e-9f ? peak_out : 1e-9f);
        if (db < atof(val)) {
            printf("FAIL expect peak >= %s dBFS, got %.1f\n", val, db);
            return 1;
        }
        printf("  ok peak %.1f dBFS\n", db);
        return 0;
    } else if (!strncmp(what, "gate", 4)) {        /* gateB.S: 303 B step S gate */
        int b, s;
        sscanf(what, "gate%d.%d", &b, &s);
        got = bstep_gate(&proj.pat[seq.ppat[PART_303A + b]].part[b].step[s]);
    } else if (!strncmp(what, "slide", 5)) {       /* slideB.S: 303 B step S slides into the next */
        int b, s;
        sscanf(what, "slide%d.%d", &b, &s);
        got = (proj.pat[seq.ppat[PART_303A + b]].part[b].step[s].flags & BS_SLIDE) != 0;
    } else if (!strncmp(what, "note", 4)) {
        int b, s;
        sscanf(what, "note%d.%d", &b, &s);
        got = proj.pat[seq.ppat[PART_303A + b]].part[b].step[s].note;
    } else if (!strncmp(what, "sound", 5)) {       /* soundT.V.I */
        int t, v, i;
        sscanf(what, "sound%d.%d.%d", &t, &v, &i);
        got = proj.sound.v[t][v][i];
    } else if (!strcmp(what, "mute"))
        got = (int)seq.mute;
    else {
        printf("FAIL unknown expect %s\n", what);
        return 1;
    }
    if (val[0] == '<' || val[0] == '>') {          /* a bound: "<30", ">0" */
        int lim = (int)strtol(val + 1, 0, 0);
        if (val[0] == '<' ? got >= lim : got <= lim) {
            printf("FAIL expect %s %s, got %d\n", what, val, got);
            return 1;
        }
        printf("  ok %s == %d (%s)\n", what, got, val);
        return 0;
    }
    if (got != (int)strtol(val, 0, 0)) {
        printf("FAIL expect %s == %s, got %d\n", what, val, got);
        return 1;
    }
    printf("  ok %s == %d\n", what, got);
    return 0;
}

#ifndef X0X_WEB
/* ---- the song commands (docs/SONGS.md): a song's fields, set and read back as the panel would ---- */
#include "chart.c"
#include <strings.h>
#include <ctype.h>

/* the words of S in place, "..." one word (its quotes dropped): how many, -1 too many, -2 an open quote, -3 text
 * straight after a closing quote */
static int words(char *s, char **w, int max)
{
    int n = 0;
    while (*s) {
        while (isspace((unsigned char)*s))
            *s++ = 0;
        if (!*s)
            break;
        if (n >= max)
            return -1;
        if (*s == '"') {
            w[n++] = ++s;
            while (*s && *s != '"')
                s++;
            if (!*s)
                return -2;
            *s++ = 0;
            if (*s && !isspace((unsigned char)*s))
                return -3;
        } else {
            w[n++] = s;
            while (*s && !isspace((unsigned char)*s))
                s++;
        }
    }
    return n;
}

static int song_part(const char *s)
{
    static const char *const N[NPARTS] = {"303A", "303B", "STAB", "SUB", "PAD"};
    int i;
    for (i = 0; i < NPARTS; i++)
        if (!strcasecmp(N[i], s))
            return i;
    return -1;
}

static int song_int(const char *s, int lo, int hi, int *v)
{
    char *e;
    long n = strtol(s, &e, 10);
    if (!*s || *e || n < lo || n > hi)
        return 0;
    *v = (int)n;
    return 1;
}

/* a song file's ENGINE values (ui.c SYNENG_N, one word each): CHORD, then FM's starts */
static const char *const SONG_ENGINE_N[SYN_TAG_FM_N + 1] = {"Chord", "Bell", "Clang", "Pad", "Screech"};

/* the sound param NAME of PART (its voice's, then the mixer's): target, voice, index; 0 if there is none */
static int song_param(int part, const char *name, int *t, int *v, int *i)
{
    int k, tt = part < NBASS ? T_303 : T_SYN;
    for (k = 0; k < NPARAMS_MAX; k++) {
        const x0x_param_t *d = tt == T_SYN && k == SYN_TAG ? 0 : engine_param(tt, part, k);
        if (d && !strcasecmp(d->name, name)) {
            *t = tt, *v = part, *i = k;
            return 1;
        }
    }
    for (k = 0; k < NPARAMS_MAX; k++) {
        const x0x_param_t *d = engine_param(T_MIX, part, k);
        if (d && !strcasecmp(d->name, name)) {
            *t = T_MIX, *v = part, *i = k;
            return 1;
        }
    }
    return 0;
}

static void song_print_params(int part, int t, int skip_tag)
{
    int k;
    for (k = 0; k < NPARAMS_MAX; k++) {
        const x0x_param_t *d = skip_tag && k == SYN_TAG ? 0 : engine_param(t, part, k);
        int val;
        if (!d)
            continue;
        val = proj.sound.v[t][part][k];
        if (d->names && val <= d->max)
            printf("sound %s %s %s\n", (const char *[]){"303A", "303B", "STAB", "SUB", "PAD"}[part], d->name,
                   d->names[val]);
        else
            printf("sound %s %s %d\n", (const char *[]){"303A", "303B", "STAB", "SUB", "PAD"}[part], d->name, val);
    }
}

#define SONG_FAIL(...) do { snprintf(err, (size_t)errlen, __VA_ARGS__); return -1; } while (0)

/* the FX and master params a song names (docs/SONGS.md): ui.c's refs for the FX page (the effect, then its knob), the
 * FX list, the MASTER page and its list, by the screen's names. Applied with pref_set, as the knob is: COMP, FILTER
 * and TAPE set the details they stand for. (FREEZE is not saved with the project: not here) */
typedef struct { uint8_t mst; const char *name; pref_t r; } song_fx_t;
static const song_fx_t SONG_FX[] = {
    {0, "REVERB DECAY", {R_ENG, T_FX, 0, FX_RV_DECAY}},  {0, "REVERB TONE", {R_ENG, T_FX, 0, FX_RV_TONE}},
    {0, "DELAY TIME", {R_ENG, T_FX, 0, FX_DL_TIME}},     {0, "DELAY FEEDBACK", {R_ENG, T_FX, 0, FX_DL_FDBK}},
    {0, "DELAY TONE", {R_ENG, T_FX, 0, FX_DL_TONE}},     {0, "DELAY TAPE", {R_TAPE, 0, 0, 0}},
    {0, "REV LOW CUT", {R_ENG, T_FX, 0, FX_RV_HPF}},     {0, "REV RETURN", {R_ENG, T_FX, 0, FX_RV_LEVEL}},
    {0, "DLY LOW CUT", {R_ENG, T_FX, 0, FX_DL_HPF}},     {0, "DLY RETURN", {R_ENG, T_FX, 0, FX_DL_LEVEL}},
    {0, "PING WIDTH", {R_ENG, T_FX, FX_VOICE(FX_DL_WIDTH), FX_INDEX(FX_DL_WIDTH)}},
    {1, "DRIVE", {R_ENG, T_FX, 0, FX_DRIVE}},            {1, "COMP", {R_ENG, T_MST, 0, MST_COMP1}},
    {1, "FILTER", {R_ENG, T_MST, 0, MST_DJF}},           {1, "THRESH", {R_ENG, T_MST, 0, MST_THRESH}},
    {1, "RATIO", {R_ENG, T_MST, 0, MST_RATIO}},          {1, "ATTACK", {R_ENG, T_MST, 0, MST_ATTACK}},
    {1, "RELEAS", {R_ENG, T_MST, 0, MST_RELEASE}},       {1, "MAKEUP", {R_ENG, T_MST, 0, MST_MAKEUP}},
    {1, "MIX", {R_ENG, T_MST, 0, MST_MIX}},              {1, "RESO", {R_ENG, T_MST, 0, MST_RESO}},
    {1, "LIMIT", {R_ENG, T_MST, 0, MST_LIMIT}},          {1, "DIST", {R_ENG, T_FX, 0, FX_DIST}},
    {1, "GLUE", {R_ENG, T_FX, 0, FX_COMP}},              {1, "VOLUME", {R_ENG, T_FX, 0, FX_VOLUME}},
};
#define NSONG_FX ((int)(sizeof SONG_FX / sizeof SONG_FX[0]))
static const char *fx_sec(int mst) { return mst ? "master" : "fx"; }

/* Q names the end of NAME, whole words, in any case */
static int fx_ends(const char *name, const char *q)
{
    size_t n = strlen(name), k = strlen(q);
    return k && (k == n || (k < n && name[n - k - 1] == ' ')) && !strcasecmp(name + n - k, q);
}

/* in section MST, the param named Q: its whole name, or the end of only one; -1 refused (ERR why) */
static int fx_find(int mst, const char *q, char *err, int errlen)
{
    int k, s, hit = -1, n = 0;
    static int checked;
    if (!checked) {                                   /* the names are the screen's: ui.c renamed one, say so */
        for (k = 0; k < NSONG_FX; k++)
            if (!pref_desc(SONG_FX[k].r) || !fx_ends(SONG_FX[k].name, caps_of(pref_name(SONG_FX[k].r))))
                SONG_FAIL("%s %s: the screen calls it %s now (host/x0x_host.c SONG_FX)", fx_sec(SONG_FX[k].mst),
                          SONG_FX[k].name, caps_of(pref_name(SONG_FX[k].r)));
        checked = 1;
    }
    for (k = 0; k < NSONG_FX; k++)
        if (SONG_FX[k].mst == mst && !strcasecmp(SONG_FX[k].name, q))
            return k;
    for (k = 0; k < NSONG_FX; k++)
        if (SONG_FX[k].mst == mst && fx_ends(SONG_FX[k].name, q))
            hit = k, n++;
    if (n == 1)
        return hit;
    if (n > 1) {
        int w = snprintf(err, (size_t)errlen, "%s %s: ", fx_sec(mst), q), m = 0;
        for (k = 0; k < NSONG_FX && w < errlen; k++)
            if (SONG_FX[k].mst == mst && fx_ends(SONG_FX[k].name, q))
                w += snprintf(err + w, (size_t)(errlen - w), "%s%s", m++ ? (m == n ? " or " : ", ") : "",
                              SONG_FX[k].name);
        if (w < errlen)
            snprintf(err + w, (size_t)(errlen - w), "?");
        return -1;
    }
    for (s = 0, k = 0; k < NSONG_FX; k++)
        if (SONG_FX[k].mst != mst && (!strcasecmp(SONG_FX[k].name, q) || fx_ends(SONG_FX[k].name, q)))
            hit = k, s++;
    if (s == 1)
        SONG_FAIL("%s %s: %s is %s param", fx_sec(mst), q, SONG_FX[hit].name, mst ? "an fx" : "a master");
    SONG_FAIL("%s: no param '%s' (docs/SONGS.md lists them)", fx_sec(mst), q);
}

/* the value S of param K: a switch's label or 0..max (TAPE: DIGI is 0); 0 refused (ERR why) */
static int fx_value(int k, const char *s, int *v, char *err, int errlen)
{
    const x0x_param_t *d = pref_desc(SONG_FX[k].r);
    int i, w;
    for (i = 0; d->names && i <= d->max; i++)
        if (!strcasecmp(d->names[i], s)) {
            *v = i;
            return 1;
        }
    if (SONG_FX[k].r.kind == R_TAPE && !strcasecmp(s, "DIGI")) {
        *v = 0;
        return 1;
    }
    if (song_int(s, 0, d->max, v))
        return 1;
    w = snprintf(err, (size_t)errlen, "%s %s: '%s' is not 0..%d", fx_sec(SONG_FX[k].mst), SONG_FX[k].name, s, d->max);
    if (SONG_FX[k].r.kind == R_TAPE && w < errlen)
        snprintf(err + w, (size_t)(errlen - w), " or DIGI");
    for (i = 0; d->names && i <= d->max && w < errlen; i++)
        w += snprintf(err + w, (size_t)(errlen - w), "%s%s", i ? " " : " or a label: ", d->names[i]);
    return 0;
}

/* W[FROM..TO) as one name, a space between: in BUF */
static const char *fx_join(char **w, int from, int to, char *buf, int len)
{
    int i, n = 0;
    buf[0] = 0;
    for (i = from; i < to && n < len; i++)
        n += snprintf(buf + n, (size_t)(len - n), "%s%s", i > from ? " " : "", w[i]);
    return buf;
}

/* fxinfo's line for param K: section, name, max, labels (-: none), value, the screen's readout; tab-separated */
static void fx_info(int k)
{
    const x0x_param_t *d = pref_desc(SONG_FX[k].r);
    char labels[200] = "-", num[24], unit[16];
    int i, n = 0, v = pref_get(SONG_FX[k].r);
    for (i = 0; d->names && i <= d->max && n < (int)sizeof labels; i++)
        n += snprintf(labels + n, sizeof labels - (size_t)n, "%s%s", i ? " " : "", d->names[i]);
    pref_value_of(SONG_FX[k].r, v, num, unit);
    printf("%s\t%s\t%d\t%s\t%d\t%s%s\n", fx_sec(SONG_FX[k].mst), SONG_FX[k].name, d->max, labels, v, num, unit);
}

static int is_song_cmd(const char *c)
{
    static const char *const N[] = {"pattern", "steps", "rate", "transpose", "tempo", "songlen", "songrow", "pcmap",
                                    "sound", "dumpline", "dumpsound", "dumpsong",
                                    "fx", "mst", "dumpfx", "fxinfo",
                                    "line", "playsong", "waitbars"};
    unsigned i;
    for (i = 0; i < sizeof N / sizeof N[0]; i++)
        if (!strcmp(c, N[i]))
            return 1;
    return 0;
}

/* a root for TB-3PO: C..B, '#', and an octave 0-5 (-1: none given); 0 if S is none */
static int line_root(const char *s, int *root, int *oct)
{
    static const int8_t SEMI[7] = {9, 11, 0, 2, 4, 5, 7};          /* A..G */
    int c = toupper((unsigned char)*s), r;
    if (c < 'A' || c > 'G')
        return 0;
    r = SEMI[c - 'A'];
    if (*++s == '#') {
        if (c == 'E' || c == 'B')
            return 0;
        r++, s++;
    }
    *oct = -1;
    if (*s && (!(*s >= '0' && *s <= '5') || s[1]))
        return 0;
    if (*s)
        *oct = *s - '0';
    *root = r;
    return 1;
}

/* line PART SEED DENSITY ACCENT SLIDE [root NOTE] [scale NAME] [len N] [oct N]: 0 done, -1 refused */
static int line_cmd(char **w, int nw, char *err, int errlen)
{
    int part, i, v[3], len = 64, root = 0, base = -1, scale = 0, range = 1;
    unsigned long seed;
    char *e;
    bpart_t *bp;
    if (nw < 6 || (nw - 6) % 2)
        SONG_FAIL("line PART SEED DENSITY ACCENT SLIDE [root NOTE] [scale NAME] [len N] [oct N]");
    if ((part = song_part(w[1])) < 0 && !song_int(w[1], 0, NPARTS - 1, &part))
        SONG_FAIL("line: no part '%s'", w[1]);
    seed = strtoul(w[2], &e, 10);
    if (!isdigit((unsigned char)w[2][0]) || *e || seed > 0xFFFFFFFFul)
        SONG_FAIL("line: seed '%s' is not a number", w[2]);
    for (i = 0; i < 3; i++)
        if (!song_int(w[3 + i], 0, 100, &v[i]))
            SONG_FAIL("line: density, accent and slide are 0..100, not '%s'", w[3 + i]);
    for (i = 6; i < nw; i += 2) {
        if (!strcmp(w[i], "root")) {
            if (!line_root(w[i + 1], &root, &base))
                SONG_FAIL("line: root '%s' is not C..B (with an octave 0..5: A1)", w[i + 1]);
        } else if (!strcmp(w[i], "scale")) {
            for (scale = 0; scale < TB3PO_NSCALES && strcasecmp(TB3PO_SCALE_NAMES[scale], w[i + 1]); scale++)
                ;
            if (scale == TB3PO_NSCALES)
                SONG_FAIL("line: no scale '%s' (MIN PHRY HARM MPEN DOR MAJ)", w[i + 1]);
        } else if (!strcmp(w[i], "len")) {
            if (!song_int(w[i + 1], 1, NSTEPS, &len))
                SONG_FAIL("line: len is 1..%d", NSTEPS);
        } else if (!strcmp(w[i], "oct")) {
            if (!song_int(w[i + 1], 1, 3, &range))
                SONG_FAIL("line: oct is 1..3 octaves");
        } else
            SONG_FAIL("line: '%s': expected root, scale, len or oct", w[i]);
    }
    bp = &proj.pat[seq.ppat[part]].part[part];
    bp->len = (uint8_t)len;
    bp->gen.root = (uint8_t)root;
    bp->gen.scale = (uint8_t)scale;
    if (base >= 0)
        bp->gen.base_oct = (uint8_t)base;
    bp->gen.oct_range = (uint8_t)range;
    bp->gen.seed = (uint32_t)seed;
    bp->gen.density = (uint8_t)v[0];
    bp->gen.accent = (uint8_t)v[1];
    bp->gen.slide = (uint8_t)v[2];
    tb3po_generate(bp);
    mark_dirty();
    return 0;
}

static void tap_button(int i)                        /* as 'tap' */
{
    held_btn |= 1u << i;
    run_ms(40);
    held_btn &= ~(1u << i);
    run_ms(40);
}

/* one song command (W[0] its name): 0 done, -1 refused (ERR why) */
static int song_cmd(char **w, int nw, char *err, int errlen)
{
    const char *c = w[0];
    int part = -1, n;
    bpart_t *bp = 0;
    if (!strcmp(c, "line"))
        return line_cmd(w, nw, err, errlen);
    if (!strcmp(c, "playsong")) {
        n = 1;
        if (nw > 2 || (nw == 2 && !song_int(w[1], 1, NSONG, &n)))
            SONG_FAIL("playsong [ROW]: ROW is 1..%d", NSONG);
        if (seq.playing)
            SONG_FAIL("playsong: stop first");
        if (n > song()->len)
            SONG_FAIL("playsong %d: the song has %d rows", n, song()->len);
        set_view(V_SONG);
        ui.song_sel = (uint8_t)(n - 1);
        ui.rec = 0;                               /* REC would write the song */
        run_ms(40);                               /* the UI sees the screen: PLAY plays the song */
        tap_button(B_PLAY);
        return 0;
    }
    if (!strcmp(c, "waitbars")) {
        int stop = nw == 3 && !strcmp(w[2], "stop");
        if ((nw != 2 && !stop) || !song_int(w[1], 1, 1024, &n))
            SONG_FAIL("waitbars N [stop]: N is 1..1024");
        if (!seq.playing)
            SONG_FAIL("waitbars: not playing");
        bar_mark_ms += (double)n * 240000.0 / (double)seq_tempo(&seq);
        /* to the block the bar line falls in, not rendered yet (0.5 ms of slack for the rounding): a STOP asked now is
         * taken at its start, before the next bar's first step, and the bar's own late (swung) steps have played */
        while (audio_due_ms + 256.0 * 1000.0 / 44100.0 + 0.5 < bar_mark_ms)
            run_ms(1);
        if (stop) {
            seq_stop(&seq);
            run_ms(12);
        }
        return 0;
    }
    if (!strcmp(c, "pattern")) {
        int p;
        if (nw != 2 || !song_int(w[1], 1, NPAT, &p))
            SONG_FAIL("pattern N: N is 1..%d", NPAT);
        if (seq.playing)
            SONG_FAIL("pattern: stop first");
        seq_chain(&seq, 0, 0);                    /* as PRESETS does: no chain, every track cued, HOME on its bank */
        seq_cue(&seq, p - 1);
        ui.pbank = (uint8_t)((p - 1) / 16);
        run_ms(8);                                /* stopped: the next audio block (256 frames, 6 ms) takes the cue */
        return 0;
    }
    if (!strcmp(c, "tempo")) {                    /* plain decimal text: 20..275, one decimal at most (tenths, exactly) */
        const char *t = nw == 2 ? w[1] : "";
        int whole = 0, tenth = 0, digits = 0;
        for (; *t >= '0' && *t <= '9' && digits < 4; t++, digits++)
            whole = whole * 10 + (*t - '0');
        if (digits && *t == '.' && t[1] >= '0' && t[1] <= '9')
            tenth = t[1] - '0', t += 2;
        if (nw != 2 || !digits || *t || whole * 10 + tenth < 200 || whole * 10 + tenth > 2750)
            SONG_FAIL("tempo BPM: 20..275, one decimal at most");
        seq.bpm = (float)(whole * 10 + tenth) / 10.0f;
        mark_dirty();
        return 0;
    }
    if (!strcmp(c, "songlen")) {
        if (nw != 2 || !song_int(w[1], 0, NSONG, &n))
            SONG_FAIL("songlen N: N is 0..%d", NSONG);
        pref_set(PR(R_SLEN, 0, 0, 0), n);
        return 0;
    }
    if (!strcmp(c, "songrow")) {
        int k, pat[NTRACKS], i, rep = 1, mute = 0;
        song_bar_t *b;
        if (nw < 8 || !song_int(w[1], 1, NSONG, &k))
            SONG_FAIL("songrow K P303A P303B PSTAB PSUB PPAD PBAR [xR] [mute PART...]: K is 1..%d, then six patterns", NSONG);
        for (i = 0; i < NTRACKS; i++)
            if (!song_int(w[2 + i], 1, NPAT, &pat[i]))
                SONG_FAIL("songrow %d: pattern '%s' is not 1..%d", k, w[2 + i], NPAT);
        for (i = 8; i < nw; i++) {
            if (w[i][0] == 'x') {
                if (!song_int(w[i] + 1, 1, 8, &rep))
                    SONG_FAIL("songrow %d: '%s': repeats are x1..x8", k, w[i]);
            } else if (!strcmp(w[i], "mute")) {
                for (i++; i < nw; i++) {
                    int p = song_part(w[i]);
                    if (p < 0)
                        SONG_FAIL("songrow %d: no part '%s'", k, w[i]);
                    mute |= 1 << p;
                }
            } else
                SONG_FAIL("songrow %d: '%s': expected xR or mute PART...", k, w[i]);
        }
        if (k - 1 > song()->len)
            SONG_FAIL("songrow %d: the song has %d rows, a row can only follow them", k, song()->len);
        song_fill(k - 1);
        b = &song()->bar[k - 1];
        for (i = 0; i < NTRACKS; i++)
            b->pat[i] = (uint8_t)(pat[i] - 1);
        b->mute = (uint8_t)(mute | (rep - 1) << 5);
        mark_dirty();
        return 0;
    }
    if (!strcmp(c, "pcmap")) {
        int pc, pat = 0;
        if (nw != 3 || !song_int(w[1], 0, NPC - 1, &pc) || (strcmp(w[2], "-") && !song_int(w[2], 1, NPAT, &pat)))
            SONG_FAIL("pcmap PC PAT: PC is 0..%d, PAT is 1..%d or - (none)", NPC - 1, NPAT);
        proj.pc_map[pc] = (uint8_t)pat;
        project_apply_pc();
        mark_dirty();
        return 0;
    }
    if (!strcmp(c, "dumpsong")) {
        int k, i, pc;
        printf("tempo %.1f\n", (double)seq.bpm);
        printf("songlen 0\n");
        for (k = 0; k < song()->len; k++) {
            const song_bar_t *b = &song()->bar[k];
            printf("songrow %d", k + 1);
            for (i = 0; i < NTRACKS; i++)
                printf(" %d", b->pat[i] + 1);
            if (SONG_REP(b) > 1)
                printf(" x%d", SONG_REP(b));
            if (b->mute & 0x1Fu) {
                printf(" mute");
                for (i = 0; i < NPARTS; i++)
                    if (b->mute & (1u << i))
                        printf(" %s", (const char *[]){"303A", "303B", "STAB", "SUB", "PAD"}[i]);
            }
            printf("\n");
        }
        for (pc = 0; pc < NPC; pc++)
            if (proj.pc_map[pc])
                printf("pcmap %d %d\n", pc, proj.pc_map[pc]);
        return 0;
    }
    if (!strcmp(c, "fx") || !strcmp(c, "mst")) {      /* fx|mst NAME... VALUE: the song's fx and master statements */
        int mst = c[0] == 'm', k, v;
        char q[120];
        if (nw < 3)
            SONG_FAIL("%s NAME VALUE", fx_sec(mst));
        if ((k = fx_find(mst, fx_join(w, 1, nw - 1, q, sizeof q), err, errlen)) < 0)
            return -1;
        if (!fx_value(k, w[nw - 1], &v, err, errlen))
            return -1;
        pref_set(SONG_FX[k].r, v);
        run_ms(1);
        return 0;
    }
    if (!strcmp(c, "dumpfx")) {                       /* in the table's order: COMP before the THRESH it sets */
        int k;
        for (k = 0; k < NSONG_FX; k++) {
            const x0x_param_t *d = pref_desc(SONG_FX[k].r);
            int v = pref_get(SONG_FX[k].r);
            if (d->names && v <= d->max)
                printf("%s %s %s\n", SONG_FX[k].mst ? "mst" : "fx", SONG_FX[k].name, d->names[v]);
            else
                printf("%s %s %d\n", SONG_FX[k].mst ? "mst" : "fx", SONG_FX[k].name, v);
        }
        return 0;
    }
    if (!strcmp(c, "fxinfo")) {                       /* fxinfo [fx|master NAME...]: a refused name is printed, "?\tWHY" */
        int k, mst;
        char q[120];
        if (nw == 1) {
            for (k = 0; k < NSONG_FX; k++)
                fx_info(k);
            return 0;
        }
        if (nw < 3 || (strcasecmp(w[1], "fx") && strcasecmp(w[1], "master") && strcasecmp(w[1], "mst")))
            SONG_FAIL("fxinfo [fx|master NAME...]");
        mst = tolower((unsigned char)w[1][0]) == 'm';
        if ((k = fx_find(mst, fx_join(w, 2, nw, q, sizeof q), err, errlen)) < 0) {
            if (strstr(err, "SONG_FX"))               /* (the table itself is wrong: that is no answer) */
                return -1;
            printf("?\t%s\n", err);
        } else
            fx_info(k);
        return 0;
    }
    /* what is left names a part */
    if (nw < 2 || (part = song_part(w[1])) < 0)
        SONG_FAIL("%s: no part '%s' (303A 303B STAB SUB PAD)", c, nw > 1 ? w[1] : "");
    bp = &proj.pat[seq.ppat[part]].part[part];
    if (!strcmp(c, "steps")) {
        char why[100];
        if (nw != 3)
            SONG_FAIL("steps PART \"chart\"");
        if (chart_parse(w[2], bp, why, sizeof why) < 0)
            SONG_FAIL("steps %s: %s", w[1], why);
        mark_dirty();
        return 0;
    }
    if (!strcmp(c, "rate")) {
        int r;
        if (nw != 3 || (r = find_name(RATE_N, NRATES, w[2])) < 0)
            SONG_FAIL("rate PART 1/16|1/16T|1/32|1/8T");
        bp->rate = (uint8_t)r;
        mark_dirty();
        return 0;
    }
    if (!strcmp(c, "transpose")) {
        if (nw != 3 || !song_int(w[2], -24, 24, &n))
            SONG_FAIL("transpose PART N: N is -24..24 semitones");
        bp->transpose = (uint8_t)(n + 24);
        mark_dirty();
        return 0;
    }
    if (!strcmp(c, "dumpline")) {
        char chart[CHART_MAXLEN];
        chart_print(bp, chart, sizeof chart);
        printf("rate %s %s\n", w[1], RATE_N[bp->rate < NRATES ? bp->rate : 0]);
        printf("transpose %s %d\n", w[1], (int)bp->transpose - 24);
        printf("steps %s \"%s\"\n", w[1], chart);
        return 0;
    }
    if (!strcmp(c, "dumpsound")) {
        if (part == PART_STAB || part == PART_PAD)    /* the engine first: the params below are its */
            printf("sound %s Engine %s\n", part == PART_STAB ? "STAB" : "PAD",
                   SONG_ENGINE_N[pref_get(PR(R_SYNENG, part, 0, 0))]);
        song_print_params(part, part < NBASS ? T_303 : T_SYN, part >= NBASS);
        song_print_params(part, T_MIX, 0);
        return 0;
    }
    if (!strcmp(c, "sound")) {
        int t, v, i, val = -1, k, by_label;
        const x0x_param_t *d;
        if (nw != 4)
            SONG_FAIL("sound PART NAME VALUE");
        if (!strcasecmp(w[2], "Engine")) {            /* the STAB's or the PAD's: its sound from that engine's start */
            for (k = 0; k <= (int)SYN_TAG_FM_N && strcasecmp(SONG_ENGINE_N[k], w[3]); k++)
                ;
            if (part != PART_STAB && part != PART_PAD)
                SONG_FAIL("sound %s Engine: only the STAB and the PAD have one", w[1]);
            if (k > (int)SYN_TAG_FM_N)
                SONG_FAIL("sound %s Engine: '%s' is not Chord, Bell, Clang, Pad or Screech", w[1], w[3]);
            pref_set(PR(R_SYNENG, part, 0, 0), k);
            run_ms(1);
            return 0;
        }
        if (!song_param(part, w[2], &t, &v, &i))
            SONG_FAIL("sound %s: no param '%s'", w[1], w[2]);
        d = engine_param(t, v, i);
        for (k = 0; d->names && k <= d->max; k++)
            if (!strcasecmp(d->names[k], w[3]))
                val = k;
        by_label = d->names && d->names[d->max][0] >= '0' && d->names[d->max][0] <= '9';   /* Rise: "3" is no bars */
        if (val < 0 && by_label)
            SONG_FAIL("sound %s %s: '%s' is not %s..%s or a label", w[1], d->name, w[3], d->names[0], d->names[d->max]);
        if (val < 0 && !song_int(w[3], 0, d->max, &val))
            SONG_FAIL("sound %s %s: '%s' is not 0..%d%s", w[1], d->name, w[3], d->max, d->names ? " or a label" : "");
        pref_set(PR(R_ENG, t, v, i), val);
        run_ms(1);
        return 0;
    }
    SONG_FAIL("%s: not a song command", c);
}

int main(int argc, char **argv)
{
    FILE *sc;
    char line[1024], out[400];
    const char *dir = argc > 2 ? argv[2] : ".";
    int lineno = 0, fails = 0;
    if (argc < 2) {
        fprintf(stderr, "usage: x0x_host SCRIPT [OUTDIR]\n");
        return 2;
    }
    sc = fopen(argv[1], "r");
    if (!sc) {
        perror(argv[1]);
        return 2;
    }
    snprintf(out, sizeof out, "%s/midi_out.txt", dir);
    midi_log = fopen(out, "w");
    if (getenv("X0X_SAID_LOG")) {                        /* a reader listens from the start, quietly: the log only */
        said_log_f = fopen(getenv("X0X_SAID_LOG"), "a");
        sim_listen = 1;
        said_print = 0;
    }
    cc_last_clear();
    boot();
    if (sim_listen) {
        static const uint8_t HELLO[] = {ANN_H0, ANN_H1, ANN_H2, ANN_HELLO, ANN_VER};
        ann_frame(HELLO, sizeof HELLO, now_ms);
    }
    while (fgets(line, sizeof line, sc)) {
        char cmd[32] = {0}, a[256] = {0}, b[64] = {0}, c[64] = {0}, line_d[64] = {0}, line_e[64] = {0};
        lineno++;
        if (line[0] == '#' || sscanf(line, "%31s %255s %63s %63s %63s %63s", cmd, a, b, c, line_d, line_e) < 1)
            continue;
        if (!strcmp(cmd, "wait"))
            run_ms((uint32_t)atoi(a));
        else if (!strcmp(cmd, "press") || !strcmp(cmd, "release") || !strcmp(cmd, "tap")) {
            int i = find_name(BTN_N, NB, a);
            if (i < 0) {
                printf("line %d: no button %s\n", lineno, a);
                return 2;
            }
            if (cmd[0] != 'r')
                held_btn |= 1u << i;
            if (cmd[0] == 't')
                run_ms(40);
            if (cmd[0] != 'p')
                held_btn &= ~(1u << i);
            run_ms(cmd[0] == 't' ? 40 : 2);
        } else if (!strcmp(cmd, "key") || !strcmp(cmd, "tapkey") || !strcmp(cmd, "slowtap")) {
            int k = key_of(a);
            if (cmd[0] == 't') {
                set_keys(held_keys | 1u << k);
                run_ms(60);
                set_keys(held_keys & ~(1u << k));
                run_ms(30);
            } else if (cmd[0] == 's') {                  /* a 60 ms tap whose release the UI sees 400 ms late (a long
                                                           * frame or a flash write between) */
                set_keys(held_keys | 1u << k);
                run_ms(2);
                now_ms += 60;
                set_keys(held_keys & ~(1u << k));
                now_ms += 400;
                run_ms(30);
            } else {
                if (!strcmp(b, "down"))
                    set_keys(held_keys | 1u << k);
                else
                    set_keys(held_keys & ~(1u << k));
                run_ms(2);
            }
        } else if (!strcmp(cmd, "turn")) {
            int e = find_name(ENC_N, NE, a), n = atoi(b), s = n > 0 ? 1 : -1;
            if (e < 0) {
                printf("line %d: no encoder %s\n", lineno, a);
                return 2;
            }
            {
                uint32_t gap = c[0] ? (uint32_t)atoi(c) : 80u;   /* turn ENC N [MS]: a detent every MS */
                for (; n; n -= s) {                   /* (80 ms, the default: no acceleration) */
                    enc_acc[e] += s;
                    run_ms(gap);
                }
            }
        } else if (!strcmp(cmd, "spin")) {              /* spin ENC N: all N detents at once, exactly N */
            int e = find_name(ENC_N, NE, a);
            if (e < 0) {
                printf("line %d: no encoder %s\n", lineno, a);
                return 2;
            }
            enc_acc[e] += atoi(b);
            accel_off = 1;                              /* a test's exact values, not a hand's speed */
            run_ms(1);
            accel_off = 0;
        } else if (!strcmp(cmd, "param")) {             /* param T V I VALUE: a sound pot, as a knob would set it */
            int t = atoi(a), v = atoi(b), i = atoi(c), val = atoi(line_d);
            if (t < 0 || t >= NTARGETS || v < 0 || v >= NVOICES_MAX || i < 0 || i >= NPARAMS_MAX) {
                printf("line %d: no param %d %d %d\n", lineno, t, v, i);
                return 2;
            }
            proj.sound.v[t][v][i] = (uint8_t)val;
            engine_set(t, v, i, val);
            run_ms(1);
        } else if (!strcmp(cmd, "master"))
            master = (uint32_t)atoi(a);
        else if (!strcmp(cmd, "midiclear")) {
            cc_last_clear();
        } else if (!strcmp(cmd, "midirate")) {
            midi_rate = (uint32_t)atoi(a);
        } else if (!strcmp(cmd, "pctdamage")) {       /* a byte of the saved PC map (after the packed stream) changed */
            static const uint8_t SO[] = {OBJ_PAT0, OBJ_PAT1, OBJ_SONG, OBJ_MOTION};
            uint32_t at = (uint32_t)(store[OBJ_PAT0][12] | store[OBJ_PAT0][13] << 8 | store[OBJ_PAT0][14] << 16) + 4u + 5u;
            int k;                                    /* at: past the packed bytes and the tag, into the map */
            for (k = 0; k < 4; k++) {                 /* the stream's bytes: object 0 from 16, the others from 4 */
                uint32_t from = k ? 4u : 16u, n = store_len[SO[k]] > (int)from ? (uint32_t)store_len[SO[k]] - from : 0u;
                if (at < n) {
                    store[SO[k]][from + at] ^= 0x5Au;
                    break;
                }
                at -= n;
            }
        } else if (!strcmp(cmd, "dataformat")) {      /* dataformat N: the saved sound and stream, both copies, as
                                                       * a firmware with another DATA_FORMAT would leave them */
            static const uint8_t DO[] = {OBJ_SOUND, OBJ_PAT0, OBJ_PAT1, OBJ_SONG, OBJ_MOTION};
            int k;
            for (k = 0; k < 5; k++)
                store[DO[k]][0] = store_prev[DO[k]][0] = (uint8_t)atoi(a);
        } else if (!strcmp(cmd, "soundcut")) {        /* the saved sound a byte short */
            store_len[OBJ_SOUND]--;
        } else if (!strcmp(cmd, "setcut")) {          /* the saved settings a byte short: damaged */
            store_len[OBJ_SET]--;
        } else if (!strcmp(cmd, "midi")) {
            uint32_t s = (uint32_t)strtoul(a, 0, 16), d1 = (uint32_t)strtoul(b, 0, 16), d2 = (uint32_t)strtoul(c, 0, 16);
            uint32_t cin = s >= 0xF0 ? 0x0F : s >> 4;
            min_q[mi_w++ % MQ] = cin | s << 8 | d1 << 16 | d2 << 24;
        } else if (!strcmp(cmd, "wav")) {
            snprintf(out, sizeof out, "%s/%s", dir, a);
            wav_open(out);
        } else if (!strcmp(cmd, "snapline")) {
            int b = atoi(a) % NPARTS;
            line_snap[b] = cur_pat()->part[b];
        } else if (!strcmp(cmd, "load"))              /* load N: every block costs N% (the guard's input) */
            load_force = atoi(a);
        else if (!strcmp(cmd, "peakreset"))
            peak_out = 0.0f;
        else if (!strcmp(cmd, "wavstop"))
            wav_close();
        else if (!strcmp(cmd, "shot")) {
            snprintf(out, sizeof out, "%s/%s", dir, a);
            png_write(out);
        } else if (!strcmp(cmd, "leds")) {
            int i;
            printf("  leds: buttons");
            for (i = 0; i < NB; i++)
                if (lit_btn >> i & 1u)
                    printf(" %s", BTN_N[i]);
            printf(" | white");
            for (i = 0; i < 16; i++)
                printf("%c", (lit_keys >> WHITE_K[i] & 1u) ? '#' : (dim_keys >> WHITE_K[i] & 1u) ? 'o' : '.');
            printf(" black");
            for (i = 0; i < 11; i++)
                printf("%c", (lit_keys >> BLACK_K[i] & 1u) ? '#' : (dim_keys >> BLACK_K[i] & 1u) ? 'o' : '.');
            printf("\n");
        } else if (!strcmp(cmd, "expect"))
            fails += expect(a, b);
        else if (!strcmp(cmd, "projimg")) {
            FILE *f;
            snprintf(out, sizeof out, "%s", a);
            if (!(f = fopen(out, "rb")) || fread(&proj, 1, sizeof proj, f) != sizeof proj) {
                fprintf(stderr, "projimg: %s is not a %zu-byte project image\n", a, sizeof proj);
                return 1;
            }
            fclose(f);
            project_save();
            memset(&proj, 0, sizeof proj);
            boot();
        } else if (!strcmp(cmd, "noise")) {             /* noise SEED: every step and lane random (no room to save) */
            uint32_t r = (uint32_t)atoi(a) | 1u, i;
            uint8_t *raw = (uint8_t *)proj.pat;
            for (i = 0; i < sizeof proj.pat + sizeof proj.arr; i++) {
                r ^= r << 13;
                r ^= r >> 17;
                r ^= r << 5;
                raw[i] = (uint8_t)r;
            }
            for (i = 0; i < NPAT; i++) {
                int k;
                for (k = 0; k < NPARTS; k++) {
                    proj.pat[i].part[k].len = 64;
                    proj.pat[i].part[k].rate = 0;
                    proj.pat[i].part[k].dir = 0;
                }
            }
            proj.arr.song.len = 0;
            for (i = 0; i < NLANE; i++)
                proj.arr.lane[i].used = 0;
        } else if (!strcmp(cmd, "cpu2")) {              /* cpu2 0|1: the simulated second core */
            plat_cpu2_set(atoi(a));
        } else if (!strcmp(cmd, "fillrandom")) {        /* fillrandom SEED [PARTS]: every pattern's steps at random
                                                         * (they pack badly: the stream spans several objects) */
            uint32_t r = (uint32_t)atoi(a) * 2654435761u + 1u, p, k, v, np = b[0] ? (uint32_t)atoi(b) : NBASS;
            if (np > NPARTS)
                np = NPARTS;
            for (p = 0; p < NPAT; p++)
                for (k = 0; k < np; k++)
                    for (v = 0; v < NSTEPS; v++) {
                        r ^= r << 13, r ^= r >> 17, r ^= r << 5;
                        proj.pat[p].part[k].step[v].note = (uint8_t)(24 + r % 72u);
                        proj.pat[p].part[k].step[v].flags = (uint8_t)((r >> 8) % 3u | ((r >> 16) & (BS_ACCENT | BS_SLIDE)));
                    }
            mark_dirty();
        } else if (!strcmp(cmd, "fillgen")) {           /* fillgen SEED: a set as played (see the top) */
            uint32_t seed = (uint32_t)atoi(a) * 2654435761u + 1u;
            int p, k, l = 0, st;
            for (p = 0; p < NPAT; p++) {
                for (k = 0; k < NPARTS; k++) {
                    bpart_t *bp = &proj.pat[p].part[k];
                    bp->gen.seed = seed + (uint32_t)(p * NPARTS + k) * 7919u;
                    tb3po_generate(bp);
                }
                for (k = 0; k < 2; k++) {
                    int t = k ? T_FX : T_303, i = k ? FX_DL_FDBK : BASS303_CUTOFF, part = k ? TRK_BAR : PART_303A;
                    l = motion_alloc(proj.arr.lane, p, part, t, 0, i);
                    if (l >= 0)
                        for (st = 0; st < 16; st++)
                            proj.arr.lane[l].val[st] = (uint8_t)(40 + st * (3 + k) + p % 5);
                }
            }
            proj.arr.song.len = 64;
            for (p = 0; p < 64; p++) {
                for (k = 0; k < NTRACKS; k++)
                    proj.arr.song.bar[p].pat[k] = (uint8_t)(p / 4 % NPAT);
                proj.arr.song.bar[p].mute = 0;
            }
            mark_dirty();
        } else if (!strcmp(cmd, "click")) {
            click_on = !strcmp(a, "on");
        } else if (!strcmp(cmd, "hold")) {              /* hold PART N1 N2 N3 N4 */
            int part = atoi(a), notes[4], st;
            bpart_t *bp;
            if (part < 0 || part >= NPARTS) {
                printf("line %d: no part %s\n", lineno, a);
                return 2;
            }
            bp = &proj.pat[seq.ppat[part]].part[part];
            notes[0] = atoi(b), notes[1] = atoi(c), notes[2] = atoi(line_d), notes[3] = atoi(line_e);
            bp->len = 64;
            for (st = 0; st < 64; st++) {
                bp->step[st].note = (uint8_t)notes[st / 16];
                bp->step[st].flags = st % 16 ? G_TIE : G_NOTE;
            }
            mark_dirty();
        } else if (!strcmp(cmd, "snapproj")) {
            memcpy(pat_snap, proj.pat, sizeof pat_snap);
        } else if (!strcmp(cmd, "fakecrash")) {
            host_crash = 1;
        } else if (!strcmp(cmd, "magic")) {            /* magic HEX: the project's magic (saved so) */
            proj.set.magic = (uint32_t)strtoul(a, 0, 16);
        } else if (!strcmp(cmd, "lane")) {             /* lane T V I S VALUE: one step of a lane, as recorded */
            int t = atoi(a), v = atoi(b), i = atoi(c), st = atoi(line_d), val = atoi(line_e), part, k = -1;
            if (line_e[0] && st >= 0 && st < NSTEPS) {
                part = engine_motion_part(t, v);
                k = motion_find(proj.arr.lane, seq.ppat[part], part, t, v, i);
                if (k < 0)
                    k = motion_alloc(proj.arr.lane, seq.ppat[part], part, t, v, i);
            }
            if (k < 0) {
                printf("line %d: no lane %d %d %d step %d\n", lineno, t, v, i, st);
                return 2;
            }
            proj.arr.lane[k].val[st] = (uint8_t)val;
        } else if (!strcmp(cmd, "lanefill")) {         /* lanefill T V I A B: a lane's every step, A on the even
                                                         * ones and B on the odd (a busy lane) */
            int t = atoi(a), v = atoi(b), i = atoi(c), part = engine_motion_part(t, v), k, st;
            k = motion_find(proj.arr.lane, seq.ppat[part], part, t, v, i);
            if (k < 0 && (k = motion_alloc(proj.arr.lane, seq.ppat[part], part, t, v, i)) < 0) {
                printf("line %d: no lane %d %d %d\n", lineno, t, v, i);
                return 2;
            }
            for (st = 0; st < NSTEPS; st++)
                proj.arr.lane[k].val[st] = (uint8_t)atoi(st & 1 ? line_e : line_d);
        } else if (!strcmp(cmd, "tearsave")) {          /* tearsave N: the next save stops after N object writes */
            store_tear = atoi(a);
        } else if (!strcmp(cmd, "reboot")) {
            store_tear = -1;                            /* the power back */
            memset(&proj, 0, sizeof proj);
            boot();
        } else if (!strcmp(cmd, "backup") || !strcmp(cmd, "restore")) {
            if (strchr(a, '/'))
                snprintf(out, sizeof out, "%s", a);
            else
                snprintf(out, sizeof out, "%s/%s", dir, a);
            if (cmd[0] == 'b') {
                if (sim_backup(out)) {
                    printf("line %d: cannot write %s\n", lineno, out);
                    return 2;
                }
            } else {                                       /* (the device's message after it: main_fm1.c) */
                restore_rc = sim_restore(out);
                ui_say(!restore_rc ? "RESTORED FROM USB" : restore_rc == 10 ? "STOP FIRST, THEN RESTORE"
                       : "RESTORE FAILED", 0);
            }
        } else if (!strcmp(cmd, "backup_damage")) {     /* a byte of a backup file changed; head: made Polly's */
            FILE *bf;
            snprintf(out, sizeof out, "%s/%s", dir, a);
            if ((bf = fopen(out, "r+b"))) {
                long n;
                fseek(bf, 0, SEEK_END);
                n = ftell(bf);
                if (!strcmp(b, "head") && n <= (long)sizeof sim_img) {
                    fseek(bf, 0, SEEK_SET);
                    if (fread(sim_img, 1, (size_t)n, bf) == (size_t)n) {
                        memcpy(sim_img, "PLYB", 4);
                        sim_wr32(sim_img + 12, sim_crc32(0, sim_img, 12));
                        sim_wr32(sim_img + n - 4, sim_crc32(0, sim_img, (size_t)n - 4));
                        fseek(bf, 0, SEEK_SET);
                        fwrite(sim_img, 1, (size_t)n, bf);
                    }
                } else {
                    int c;
                    fseek(bf, n / 2, SEEK_SET);
                    c = fgetc(bf);
                    fseek(bf, n / 2, SEEK_SET);
                    fputc(c ^ 1, bf);
                }
                fclose(bf);
            }
        } else if (!strcmp(cmd, "listen")) {
            static const uint8_t HELLO[] = {ANN_H0, ANN_H1, ANN_H2, ANN_HELLO, ANN_VER};
            sim_listen = 1;
            said_len = 0;
            said_log[0] = 0;
            ann_frame(HELLO, sizeof HELLO, now_ms);
            run_ms(40);
        } else if (!strcmp(cmd, "speakdump")) {        /* every screen's text for a screen reader, to stdout */
            speak_dump();
        } else if (!strcmp(cmd, "where")) {
            static const uint8_t WHERE[] = {ANN_H0, ANN_H1, ANN_H2, ANN_WHERE};
            ann_frame(WHERE, sizeof WHERE, now_ms);
            run_ms(40);
        } else if (!strcmp(cmd, "said_none")) {
            if (said_count) {
                printf("line %d: said_none: %u said\n", lineno, said_count);
                fails++;
            }
        } else if (!strcmp(cmd, "said")) {
            char *t = line + 4, *e;
            while (*t == ' ')
                t++;
            e = t + strlen(t);
            while (e > t && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' '))
                *--e = 0;
            if (!strstr(said_log, t)) {
                printf("line %d: said \"%s\": not said (since the last check: %s)\n", lineno, t,
                       said_len ? said_log : "nothing\n");
                fails++;
            }
            said_len = 0;
            said_log[0] = 0;
            said_count = 0;                             /* (said_none: nothing since this check) */
        } else if (!strcmp(cmd, "echo"))
            printf("%s", line + 5);
        else if (is_song_cmd(cmd)) {                    /* the song commands: words, "..." as one */
            char lw[1024], err[240], *w[24];
            int nw;
            strcpy(lw, line);
            nw = words(lw, w, 24);
            if (nw < 0) {
                printf("line %d: %s\n", lineno, nw == -1 ? "too many words" : nw == -2 ? "a quote is not closed" : "text right after a closing quote");
                return 2;
            }
            if (song_cmd(w, nw, err, sizeof err) < 0) {
                printf("line %d: %s\n", lineno, err);
                return 2;
            }
        } else {
            printf("line %d: unknown command %s\n", lineno, cmd);
            return 2;
        }
    }
    wav_close();
    if (midi_log)
        fclose(midi_log);
    printf("host: %u ms simulated, %u blits, render %.1f%% of real time (host CPU)%s\n", now_ms, blits,
           render_budget_ns_total > 0 ? 100.0 * render_ns_total / render_budget_ns_total : 0.0,
           fails ? ", EXPECTATIONS FAILED" : "");
    if (getenv("X0X_PROFILE")) {
        static const char *const N[ENG_PROF_N] = {"303A", "303B+SYN", "FX", "MASTER", "SEQ"};
        uint64_t tot = 0;
        int k;
        for (k = 0; k < ENG_PROF_N; k++)
            tot += prof_tot[k];
        printf("profile (share of the render, ns per sample):");
        for (k = 0; k < ENG_PROF_N; k++)
            printf(" %s %.1f%% (%.1f)", N[k], tot ? 100.0 * (double)prof_tot[k] / (double)tot : 0.0,
                   ins_frames ? (double)prof_tot[k] / (double)ins_frames : 0.0);
        if (prof_c2 && ins_frames)
            printf("; the second core %.1f ns per sample", (double)prof_c2 * 1000.0 / 24.0 / (double)ins_frames);
        printf("\n");
    }
    if (ins_frames && ins_total)
        printf("host: playing, %.0f instructions / sample (mean), %.0f in the worst block\n",
               (double)ins_total / (double)ins_frames, (double)ins_block_max / 256.0);
    return fails ? 1 : 0;
}
#endif /* X0X_WEB */
