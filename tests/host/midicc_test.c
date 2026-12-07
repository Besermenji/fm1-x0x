/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X's MIDI CC map (firmware/src/app/engine.c): every CC that is not an alias is the one its pot sends back, on its own role; a value sent and taken back in
 * is the value it was, for every pot's range; the aliases are never sent. */
#include <stdio.h>
#include "../../firmware/src/dsp/stab.h"
#include "../../firmware/src/dsp/sub.h"
#include "../../firmware/src/app/engine.h"
#include "../../firmware/src/app/plat.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* the platform engine.c needs (nothing plays here) */
int plat_cpu2_run(void (*fn)(uint32_t), uint32_t a) { (void)fn; (void)a; return 0; }
int plat_cpu2_wait(void) { return 0; }
uint32_t plat_cycles(void) { return 0; }
uint32_t plat_ticks24(void) { return 0; }
int plat_midi_in(uint32_t *p) { (void)p; return 0; }
uint32_t plat_master(void) { return 4096; }
int plat_slot_zones(int k) { (void)k; return 0; }
const uint8_t *plat_slot(int k, int z, uint32_t *n, uint32_t *r, char nm[9]) { (void)k; (void)z; (void)n; (void)r; (void)nm; return 0; }
static uint32_t sent[4], nsent;
void plat_midi_out(uint32_t p) { if (nsent < 4) sent[nsent] = p; nsent++; }
void plat_midi_out_main(uint32_t p) { plat_midi_out(p); }
int plat_midi_out_room(void) { return 64; }

int main(void)
{
    static const uint8_t DEF_CH[NPARTS] = {1, 2, 3, 4, 5};
    int role, cc, t, v, i, k, x, r2, mapped = 0;
    for (k = 0; k < NPARTS; k++)
        seq.ch[k] = DEF_CH[k];
    engine_cc_config(CC_OUT_KNOBS, 0);
    /* every CC there is: an alias or the pot's own; what the pot sends comes back as it was */
    for (role = 0; role <= CC_ROLE_MIX; role++)
        for (cc = 0; cc < 128; cc++) {
            const x0x_param_t *d;
            int own, alias;
            if (!engine_cc_param(role, cc, &t, &v, &i))
                continue;
            d = engine_param(t, v, i);
            CHECK(d != 0, "role %d CC %d: no pot", role, cc);
            if (!d)
                continue;
            own = engine_cc_of(t, v, i, &r2);
            alias = (role < NPARTS && (cc == 74 || cc == 71 || cc == 75)) ||
                    (role == CC_ROLE_MIX && (cc == 74 || (cc >= 102 && cc < 102 + NPARTS)));
            if (alias) {
                CHECK(own != cc, "role %d CC %d is an alias and is sent", role, cc);
                continue;
            }
            mapped++;
            CHECK(own == cc && r2 == role, "role %d CC %d: its pot sends CC %d on role %d", role, cc, own, r2);
            for (x = 0; x <= d->max; x++) {
                int y, back;
                nsent = 0;
                engine_cc_send(t, v, i, x);
                CHECK(nsent >= 1, "role %d CC %d: nothing sent", role, cc);
                y = (int)(sent[0] >> 24 & 0x7Fu);
                CHECK((sent[0] >> 16 & 0x7Fu) == (uint32_t)cc && (sent[0] >> 8 & 0xFFu) == (0xB0u | (uint32_t)engine_cc_chan(role)),
                      "role %d CC %d: sent as %08X", role, cc, sent[0]);
                back = (y * d->max + 63) / 127;                     /* (midicc.c cc_in) */
                CHECK(back == x, "role %d CC %d (max %d): %d went out as %d, came back %d", role, cc, d->max, x, y, back);
                if (back != x)
                    break;
            }
        }
    CHECK(mapped == 93, "%d CCs mapped (93: two 303s 32, STAB 16, SUB 16, PAD 19, the mix 10)", mapped);
    /* the STAB's knobs on its channel: 16-27 in page order (and 74, 71, 75) */
    CHECK(engine_cc_param(PART_STAB, 16, &t, &v, &i) && t == T_SYN && v == PART_STAB && i == 0, "STAB CC 16: CUTOFF");
    CHECK(engine_cc_param(PART_STAB, 27, &t, &v, &i) && t == T_SYN && i == 11, "STAB CC 27: DRIVE");
    CHECK(!engine_cc_param(PART_STAB, 28, &t, &v, &i), "STAB CC 28: nothing");
    CHECK(engine_cc_param(PART_STAB, 75, &t, &v, &i) && i == STAB_FDECAY, "STAB CC 75: the filter's decay, as a 303's");
    /* the PAD's on its channel: the STAB's twelve, then DRIFT, NOISE, RISE on 28-30, and the same aliases; each
     * sent back as its own CC on its channel */
    for (k = 0; k < PAD_NPARAMS; k++) {
        CHECK(engine_cc_param(PART_PAD, 16 + k, &t, &v, &i) && t == T_SYN && v == PART_PAD && i == k, "PAD CC %d", 16 + k);
        CHECK(engine_cc_of(T_SYN, PART_PAD, k, &r2) == 16 + k && r2 == PART_PAD, "PAD knob %d sends CC %d", k, 16 + k);
        nsent = 0;
        engine_cc_send(T_SYN, PART_PAD, k, 0);
        CHECK(nsent == 1 && (sent[0] >> 16 & 0x7Fu) == (uint32_t)(16 + k) && (sent[0] >> 8 & 0xFFu) == (0xB0u | DEF_CH[PART_PAD]),
              "PAD knob %d out on channel 6", k);
    }
    CHECK(!engine_cc_param(PART_PAD, 31, &t, &v, &i) && engine_cc_of(T_SYN, PART_PAD, SYN_TAG, &r2) < 0, "PAD: no CC past 30, none for the tag");
    CHECK(engine_cc_param(PART_PAD, 74, &t, &v, &i) && t == T_SYN && v == PART_PAD && i == STAB_CUTOFF, "PAD CC 74: CUTOFF");
    CHECK(engine_cc_param(PART_PAD, 71, &t, &v, &i) && v == PART_PAD && i == STAB_RESO, "PAD CC 71: RESO");
    CHECK(engine_cc_param(PART_PAD, 75, &t, &v, &i) && v == PART_PAD && i == STAB_FDECAY, "PAD CC 75: the filter's decay");
    /* the SUB's on its channel: its twelve in page order on 16-27, 74 CUTOFF, 71 RESO, 75 DECAY */
    for (k = 0; k < SUB_NPARAMS; k++) {
        CHECK(engine_cc_param(PART_SUB, 16 + k, &t, &v, &i) && t == T_SYN && v == PART_SUB && i == k, "SUB CC %d", 16 + k);
        CHECK(engine_cc_of(T_SYN, PART_SUB, k, &r2) == 16 + k && r2 == PART_SUB, "SUB knob %d sends CC %d", k, 16 + k);
        nsent = 0;
        engine_cc_send(T_SYN, PART_SUB, k, 0);
        CHECK(nsent == 1 && (sent[0] >> 16 & 0x7Fu) == (uint32_t)(16 + k) && (sent[0] >> 8 & 0xFFu) == (0xB0u | DEF_CH[PART_SUB]),
              "SUB knob %d out on channel 5", k);
    }
    CHECK(!engine_cc_param(PART_SUB, 28, &t, &v, &i) && engine_cc_of(T_SYN, PART_SUB, SYN_TAG, &r2) < 0, "SUB: no CC past 27, none for the tag");
    CHECK(engine_cc_param(PART_SUB, 74, &t, &v, &i) && t == T_SYN && v == PART_SUB && i == SUB_CUTOFF, "SUB CC 74: CUTOFF");
    CHECK(engine_cc_param(PART_SUB, 71, &t, &v, &i) && v == PART_SUB && i == SUB_RESO, "SUB CC 71: RESO");
    CHECK(engine_cc_param(PART_SUB, 75, &t, &v, &i) && v == PART_SUB && i == SUB_DECAY, "SUB CC 75: DECAY");
    CHECK(engine_cc_param(PART_SUB, 7, &t, &v, &i) && t == T_MIX && v == PART_SUB && i == MX_LEVEL, "SUB: CC 7");
    CHECK(engine_cc_param(PART_PAD, 7, &t, &v, &i) && t == T_MIX && v == PART_PAD && i == MX_LEVEL, "PAD: CC 7");
    CHECK(engine_cc_param(CC_ROLE_MIX, 106, &t, &v, &i) && t == T_MIX && v == PART_PAD, "106: PAD's level");
    /* a part's level also goes out on MIX MIDI CH's 102-106 */
    nsent = 0;
    engine_cc_send(T_MIX, PART_303B, MX_LEVEL, 100);
    CHECK(nsent == 2 && (sent[1] >> 16 & 0x7Fu) == 103 && (sent[1] >> 8 & 0xFFu) == 0xB0u, "303 B level on 103");
    /* OFF sends nothing; a part whose channel is OFF neither (but its level still on MIX MIDI CH) */
    engine_cc_config(CC_OUT_OFF, 0);
    nsent = 0;
    engine_cc_send(T_303, 0, 0, 64);
    CHECK(nsent == 0, "CC OUT OFF sent %u", nsent);
    engine_cc_config(CC_OUT_KNOBS, 0);
    seq.ch[PART_303A] = SEQ_CH_OFF;
    nsent = 0;
    engine_cc_send(T_303, 0, 0, 64);
    CHECK(nsent == 0, "303 A's channel OFF sent %u", nsent);
    nsent = 0;
    engine_cc_send(T_MIX, PART_303A, MX_LEVEL, 64);
    CHECK(nsent == 1 && (sent[0] >> 16 & 0x7Fu) == 102, "303 A's level on MIX MIDI CH only");
    printf(fails ? "midicc: %d FAILED\n" : "midicc: all ok\n", fails);
    return fails != 0;
}
