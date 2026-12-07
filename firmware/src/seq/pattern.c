/* SPDX-License-Identifier: GPL-3.0-only */
/* X0X pattern defaults. */
#include "pattern.h"
#include "tb3po.h"

void pattern_init(pattern_t *p, uint32_t seed_a, uint32_t seed_b)
{
    /* each part's base octave: 303 B sits an octave above A, STAB and PAD in the middle, SUB low */
    static const uint8_t BASE_OCT[NPARTS] = {1, 2, 3, 1, 3};
    uint32_t i, b;
    uint8_t *z = (uint8_t *)p;
    for (i = 0; i < sizeof *p; i++)
        z[i] = 0;
    for (b = 0; b < NPARTS; b++) {
        bpart_t *bp = &p->part[b];
        bp->len = 16;
        bp->rate = RATE_16;
        bp->dir = DIR_FWD;
        bp->transpose = 24;
        tb3po_defaults(&bp->gen, b == PART_303A ? seed_a : b == PART_303B ? seed_b : seed_a ^ b * 0x9E3779B9u);
        bp->gen.base_oct = BASE_OCT[b];
        if (b == PART_STAB) {         /* chords: fewer of them than a 303 line's notes, few slides */
            bp->gen.density = 40;
            bp->gen.accent = 30;
            bp->gen.slide = 10;
        }
        if (b == PART_SUB) {          /* the low end: few notes under the 303's line */
            bp->gen.density = 30;
            bp->gen.accent = 15;
            bp->gen.slide = 20;
        }
        if (b == PART_PAD) {          /* long chords: very few of them, none slid */
            bp->gen.density = 15;
            bp->gen.accent = 10;
            bp->gen.slide = 0;
        }
        for (i = 0; i < NSTEPS; i++) {
            bp->step[i].note = (uint8_t)(12 * (bp->gen.base_oct + 1) + bp->gen.root);
            bp->step[i].flags = G_REST;
        }
    }
}
