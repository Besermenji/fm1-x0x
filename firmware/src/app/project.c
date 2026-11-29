/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X project: the settings, the sound, the 32 patterns, the song and the motion lanes.
 *
 * The settings and the sound are one storage object each, as they are. The patterns, the song and
 * the lanes (~30 KB, mostly empty steps) are one stream packed with lz.c across the four objects
 * OBJ_PAT0, OBJ_PAT1, OBJ_SONG, OBJ_MOTION (STREAM_OBJ). The first carries the raw length and a
 * CRC of the raw bytes, so a stream torn by a power cut between two objects, or one that does not
 * unpack, is never loaded as garbage: the objects' previous copies (storage.c keeps two) are tried
 * instead, which give the save before; only when no mix of copies checks out, the defaults. A save packs once to measure (nothing is
 * written if it would not fit: "MEMORY FULL") and once to write; an object whose bytes did not
 * change is not written again.
 *
 * The PC map follows the packed stream, outside it (PCT_*: a tag, the map, its CRC): a damaged map loads
 * empty and leaves the project as it is.
 *
 * Every object carries a format number, and the settings carry PROJ_MAGIC: settings that load without it are
 * another format's, so nothing else is read and the defaults stand. Settings that do not load at all (damaged,
 * or none saved) leave their defaults, and the sound and the stream load if they check out. The settings have their own
 * number, SET_FORMAT, apart from the sound's and the stream's DATA_FORMAT: when only those do not load
 * (a new layout, or damage), the settings and the PC map are kept. For the map, the stream's 16-byte header,
 * its objects' order and their 4-byte format words stay as they are. */
#include "x0x.h"
#include "lz.c"

project_t proj;

static const uint8_t STREAM_OBJ[] = {OBJ_PAT0, OBJ_PAT1, OBJ_SONG, OBJ_MOTION};
#define NSTREAM ((int)sizeof STREAM_OBJ)
#define STREAM_HDR 16u                  /* in the first object: format, raw length, raw CRC, packed length */
#define STREAM_CAP (NSTREAM * (PLAT_STORE_MAX - 4u) - (STREAM_HDR - 4u))
#define RAW_OFF __builtin_offsetof(project_t, pat)
#define RAW_LEN (__builtin_offsetof(project_t, pc_map) - RAW_OFF)   /* the patterns and the arrangement, contiguous */
typedef char raw_fits[(RAW_LEN < 0xFFFFu) ? 1 : -1];
typedef char raw_contiguous[(__builtin_offsetof(project_t, arr) == RAW_OFF + sizeof proj.pat) ? 1 : -1];
#define PCT_MAGIC 0x314D4350u           /* "PCM1": the PC map after the stream */
#define PCT_LEN (4u + NPC + 4u)         /* the tag, the map, the map's CRC */

static void arrange_defaults(void);
static uint32_t packed_len;             /* the last save's (or load's) packed stream, bytes */

void project_defaults(void)
{
    int i;
    proj.set.magic = PROJ_MAGIC;
    proj.set.format = SET_FORMAT;
    proj.set.palette = 1;                /* amber */
    proj.set.keyled = 1;
    proj.set.keysound = 0;
    proj.set.autosave_off = 0;
    proj.set.clk_out = 1;
    proj.set.notes_out = 0;
    proj.set.bpm_x10 = 1250;
    engine_sound_defaults(&proj.sound);
    arrange_defaults();
    /* the 303 lines start empty: OCT+ on TB-3PO (or keyboard mode) writes one */
    for (i = 0; i < NPAT; i++)
        pattern_init(&proj.pat[i], 0x3B0u + (uint32_t)i * 977u, 0x5A1u + (uint32_t)i * 613u);
}

/* how full the stream's room is, in % (GLO > ABOUT) */
int project_mem_pct(void) { return (int)(((packed_len + PCT_LEN) * 100u + STREAM_CAP - 1u) / STREAM_CAP); }

/* object payload: format word + body */
static uint8_t io_buf[PLAT_STORE_MAX] __attribute__((aligned(4)));

/* what each object last held on the flash (a hash of its payload), so a save writes only the
 * objects that changed: an autosave usually erases one or two sectors, not six */
static uint32_t stored_hash[OBJ_NOBJ];
static uint8_t stored_known[OBJ_NOBJ];
static uint32_t hash_of(const uint8_t *p, uint32_t n)        /* FNV-1a */
{
    uint32_t h = 2166136261u;
    while (n--)
        h = (h ^ *p++) * 16777619u;
    return h;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t crc32_of(const uint8_t *p, uint32_t n)       /* zlib CRC-32, 4 bits per step */
{
    static const uint32_t T[16] = {
        0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
        0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu};
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        c = (c >> 4) ^ T[c & 15u];
        c = (c >> 4) ^ T[c & 15u];
    }
    return ~c;
}

/* the object is the n bytes of io_buf, format word included; written only if they changed */
static int save_buf(uint32_t obj, uint32_t n)
{
    uint32_t h = hash_of(io_buf, n);
    int rc;
    if (stored_known[obj] && stored_hash[obj] == h)
        return 0;                                    /* the flash already holds exactly this */
    rc = plat_store_save(obj, io_buf, n);
    stored_known[obj] = rc == 0;
    stored_hash[obj] = h;
    return rc;
}

static int load_obj(uint32_t obj, uint32_t format, void *dst, uint32_t len)
{
    int n = plat_store_load(obj, io_buf, sizeof io_buf);
    uint32_t i;
    if (n < 0 || (uint32_t)n != len + 4u || get32(io_buf) != format)
        return -1;
    for (i = 0; i < len; i++)
        ((uint8_t *)dst)[i] = io_buf[4u + i];
    stored_known[obj] = 1;
    stored_hash[obj] = hash_of(io_buf, len + 4u);
    return 0;
}

static int save_obj(uint32_t obj, uint32_t format, const void *src, uint32_t len)
{
    uint32_t i;
    if (len + 4u > sizeof io_buf)
        return -1;
    put32(io_buf, format);
    for (i = 0; i < len; i++)
        io_buf[4u + i] = ((const uint8_t *)src)[i];
    return save_buf(obj, len + 4u);
}

typedef char sound_fits[(sizeof(sound_t) + 4u <= PLAT_STORE_MAX) ? 1 : -1];

static void arrange_defaults(void)
{
    uint32_t i;
    uint8_t *z = (uint8_t *)&proj.arr;
    for (i = 0; i < sizeof proj.arr; i++)
        z[i] = 0;
    for (i = 0; i < NPC; i++)
        proj.pc_map[i] = 0;
}

/* ---- the packed stream ---------------------------------------------------------------------- */

/* the writer: fills io_buf after the object's header and writes it when full (measure: counts only) */
typedef struct {
    int measure, k, err;
    uint32_t fill, total;
} st_out_t;

static int st_flush(st_out_t *o)
{
    int rc = save_buf(STREAM_OBJ[o->k], o->fill);
    o->k++;
    o->fill = 4u;
    put32(io_buf, DATA_FORMAT);
    return rc;
}

static int st_put(void *ctx, const uint8_t *p, uint32_t n)
{
    st_out_t *o = ctx;
    o->total += n;
    if (o->measure)
        return o->total > STREAM_CAP ? -1 : 0;
    while (n) {
        if (o->fill == PLAT_STORE_MAX) {
            if (o->k + 1 >= NSTREAM || st_flush(o)) {
                o->err = 1;
                return -1;
            }
        }
        io_buf[o->fill++] = *p++;
        n--;
    }
    return 0;
}

static int save_stream(void)
{
    const uint8_t *raw = (const uint8_t *)&proj + RAW_OFF;
    uint32_t crc = crc32_of(raw, RAW_LEN);
    st_out_t o = {1, 0, 0, 0, 0};
    lz_sink_t sink = {st_put, &o};
    uint8_t pct[PCT_LEN];                             /* the PC map, after the stream */
    uint32_t i;
    put32(pct, PCT_MAGIC);
    for (i = 0; i < NPC; i++)
        pct[4u + i] = proj.pc_map[i];
    put32(pct + 4u + NPC, crc32_of(proj.pc_map, NPC));
    if (lz_compress(raw, RAW_LEN, &sink))
        return -7;                                    /* would not fit: nothing written */
    packed_len = o.total;
    if (st_put(&o, pct, PCT_LEN))
        return -7;
    o.measure = 0;
    o.total = 0;
    o.fill = STREAM_HDR;
    put32(io_buf, DATA_FORMAT);
    put32(io_buf + 4, RAW_LEN);
    put32(io_buf + 8, crc);
    put32(io_buf + 12, packed_len);
    if (lz_compress(raw, RAW_LEN, &sink) || st_put(&o, pct, PCT_LEN) || o.err || st_flush(&o))
        return -3;
    while (o.k < NSTREAM)                             /* the objects past the stream: empty */
        if (st_flush(&o))
            return -3;
    return 0;
}

/* the reader: the objects in turn, from io_buf */
typedef struct {
    int k, n;
    uint32_t pos, left, prev;                         /* prev: bit k, object k from its previous copy */
} st_in_t;

static int stream_obj_load(int k, uint32_t prev)      /* object k of the stream into io_buf, its copy per prev */
{
    return (prev >> k) & 1u ? plat_store_load_prev(STREAM_OBJ[k], io_buf, sizeof io_buf)
                            : plat_store_load(STREAM_OBJ[k], io_buf, sizeof io_buf);
}

static int st_get(void *ctx)
{
    st_in_t *s = ctx;
    if (!s->left)
        return -1;
    while (s->pos >= (uint32_t)s->n) {
        if (++s->k >= NSTREAM)
            return -1;
        s->n = stream_obj_load(s->k, s->prev);
        if (s->n < 4 || get32(io_buf) != DATA_FORMAT)
            return -1;
        stored_known[STREAM_OBJ[s->k]] = !((s->prev >> s->k) & 1u);   /* a previous copy: written again next save */
        stored_hash[STREAM_OBJ[s->k]] = hash_of(io_buf, (uint32_t)s->n);
        s->pos = 4u;
    }
    s->left--;
    return io_buf[s->pos++];
}

/* the PC map from its PCT_LEN bytes, if their tag and CRC check out */
static void pct_take(const uint8_t *pct)
{
    uint32_t i;
    if (get32(pct) == PCT_MAGIC && get32(pct + 4u + NPC) == crc32_of(pct + 4u, NPC))
        for (i = 0; i < NPC; i++)
            proj.pc_map[i] = pct[4u + i] <= NPAT ? pct[4u + i] : 0;
}

/* 0 = loaded; -1 = not there or not good (proj's patterns and arrangement then hold garbage) */
static int load_stream(int n, uint32_t prev)
{
    uint8_t *raw = (uint8_t *)&proj + RAW_OFF;
    uint32_t crc = get32(io_buf + 8), plen = get32(io_buf + 12), i;
    st_in_t s = {0, n, STREAM_HDR, plen, prev};
    lz_src_t src = {st_get, &s};
    uint8_t pct[PCT_LEN];
    if (n < (int)STREAM_HDR || get32(io_buf + 4) != RAW_LEN || plen > STREAM_CAP)
        return -1;
    stored_known[STREAM_OBJ[0]] = !(prev & 1u);
    stored_hash[STREAM_OBJ[0]] = hash_of(io_buf, (uint32_t)n);
    if (lz_decompress(&src, raw, RAW_LEN) || crc32_of(raw, RAW_LEN) != crc)
        return -1;
    for (i = 0; i < NPC; i++)                        /* the PC map after it; damaged: an empty one */
        proj.pc_map[i] = 0;
    if (!s.left) {
        int b = 0;
        s.left = PCT_LEN;
        for (i = 0; i < PCT_LEN && (b = st_get(&s)) >= 0; i++)
            pct[i] = (uint8_t)b;
        if (b >= 0)
            pct_take(pct);
    }
    packed_len = plen;
    return 0;
}

/* the stream does not load: the PC map all the same, from the newest copy. It lies past the packed bytes the
 * header counts; neither those nor the format words are looked at */
static void pc_map_salvage(void)
{
    uint8_t pct[PCT_LEN];
    uint32_t skip = 0, got = 0;
    int k;
    for (k = 0; k < NSTREAM && got < PCT_LEN; k++) {
        int n = stream_obj_load(k, 0);
        uint32_t pos = k ? 4u : STREAM_HDR;
        if (n < (int)pos)
            return;
        if (!k && (skip = get32(io_buf + 12)) > NSTREAM * PLAT_STORE_MAX)
            return;
        if (skip >= (uint32_t)n - pos) {
            skip -= (uint32_t)n - pos;
            continue;
        }
        for (pos += skip, skip = 0; pos < (uint32_t)n && got < PCT_LEN; pos++)
            pct[got++] = io_buf[pos];
    }
    if (got == PCT_LEN)
        pct_take(pct);
}

static void patterns_defaults(void)
{
    int i;
    for (i = 0; i < NPAT; i++)
        pattern_init(&proj.pat[i], 0x3B0u + (uint32_t)i * 977u, 0x5A1u + (uint32_t)i * 613u);
}

/* the flash was written behind project.c's back (a restore over USB, backup.c): what it knew the objects held is gone,
 * so the next save writes each one */
void project_flash_changed(void)
{
    int i;
    for (i = 0; i < OBJ_NOBJ; i++)
        stored_known[i] = 0;
}

/* a stream object 0 (n bytes in io_buf) of this format, loaded: 0 */
static int stream_try(int n, uint32_t prev)
{
    return n >= 4 && get32(io_buf) == DATA_FORMAT ? load_stream(n, prev) : -1;
}

/* each object is read straight into its place in proj: a load copies only a valid payload */
int project_load(void)
{
    int bad = 0, k;
    uint32_t reset;
    settings_t set;
    project_defaults();
    packed_len = 0;
    if (!load_obj(OBJ_SET, SET_FORMAT, &set, sizeof set)) {
        if (set.magic != PROJ_MAGIC)
            return -1;                                /* another format's: nothing else is read */
        proj.set = set;
    } else
        bad = 1;                                      /* none, or damaged: the settings' defaults. The sound and
                                                       * the stream are checked on their own */
    if (load_obj(OBJ_SOUND, DATA_FORMAT, &proj.sound, sizeof proj.sound))
        bad = 1;
    reset = engine_sound_check(&proj.sound);          /* (a T_SYN voice of another engine: its defaults) */
    if (stream_try(plat_store_load(OBJ_PAT0, io_buf, sizeof io_buf), 0)) {
        uint32_t prev = 0;                            /* torn (a power cut mid-save) or broken: the previous */
        int ok = 0, b;                                /* copies, fewest first (the newest save that checks out) */
        for (b = 1; b <= NSTREAM && !ok; b++)
            for (prev = 1; prev < (1u << NSTREAM) && !ok; prev++) {
                if ((uint32_t)__builtin_popcount(prev) != (uint32_t)b)
                    continue;
                ok = stream_try(stream_obj_load(0, prev), prev) == 0;
            }
        if (!ok) {                                    /* nothing checks out: the defaults, not garbage */
            patterns_defaults();
            arrange_defaults();
            pc_map_salvage();
            bad = 1;
        }
    }
    if (proj.arr.song.len > NSONG)
        proj.arr.song.len = NSONG;
    for (k = 0; k < NLANE; k++) {                     /* a reset voice's motion and p-locks: they set another */
        const lane_t *l = &proj.arr.lane[k];          /* engine's knobs */
        if (l->used && l->t == T_SYN && (reset >> l->v & 1u))
            motion_clear(proj.arr.lane, k);
    }
    return bad ? -1 : 0;
}

void project_apply_io(void)
{
    static const uint8_t DEF[NPARTS] = {1, 2, 3, 4, 5};   /* channels 2-6 (never 10: the TR-8S's patterns) */
    int p;
    seq.send_clock = proj.set.clk_out;
    seq.send_notes = proj.set.notes_out;
    for (p = 0; p < NPARTS; p++) {
        int v = proj.set.midi_ch[p];
        seq.ch[p] = (uint8_t)(!v ? DEF[p] : v > 16 ? SEQ_CH_OFF : v - 1);
    }
    engine_out_loud(proj.set.out_loud);
    engine_usb_full(proj.set.usb_full);
    project_apply_cc();
    project_apply_pc();
}

void project_apply_pc(void)
{
    engine_pc_config(proj.set.pc_ch >= 1 && proj.set.pc_ch <= 16 ? proj.set.pc_ch - 1 : SEQ_CH_OFF, proj.pc_map);
}

void project_apply_cc(void)
{
    engine_cc_config(proj.set.cc_out <= CC_OUT_ALL ? proj.set.cc_out : CC_OUT_OFF,
                     !proj.set.mix_ch ? 0 : proj.set.mix_ch > 16 ? SEQ_CH_OFF : proj.set.mix_ch - 1);
}

/* 0 = saved and verified; -7 = the patterns, song and motion do not fit (nothing was written) */
int project_save(void)
{
    int p;
    for (p = 0; p < NPARTS; p++)
        proj.set.midi_ch[p] = (uint8_t)(seq.ch[p] == SEQ_CH_OFF ? 17 : seq.ch[p] + 1);
    proj.set.bpm_x10 = (uint16_t)(seq.bpm * 10.0f + 0.5f);
    proj.set.clk_out = seq.send_clock;
    proj.set.notes_out = seq.send_notes;
    if (save_obj(OBJ_SET, SET_FORMAT, &proj.set, sizeof proj.set))
        return -1;
    if (save_obj(OBJ_SOUND, DATA_FORMAT, &proj.sound, sizeof proj.sound))
        return -2;
    return save_stream();
}

int project_save_settings(void) { return save_obj(OBJ_SET, SET_FORMAT, &proj.set, sizeof proj.set); }
