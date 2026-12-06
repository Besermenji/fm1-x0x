/* SPDX-License-Identifier: GPL-3.0-only */
/* The step chart: a part's steps as text, one token per step (docs/SONGS.md).
 *
 *   C2 note   C2^ accent   C2~ slide into the next step   C2^~ both
 *   -  tie    -~ tie that slides on   -^ -E2 -E2^~ a tie's own accent / note   .  rest      | ignored
 *
 * A tie plays only when it starts with nothing sounding (after a rest, or the part turned round): then it is a
 * note of its own, with its own note and accent. `-` carries the note before it; `-E2` says its own.
 *
 * Host only (the simulator's `steps` and `dumpline`, and the song tools' tests). */
#pragma once
#include "seq/pattern.h"

#define CHART_NOTE_MIN 12              /* C0 */
#define CHART_NOTE_MAX 108             /* C8 */
#define CHART_MAXLEN 700               /* chart_print's longest text: 64 tokens, 16 bars, a NUL */

/* PART's steps from CHART: step[0..n-1], len = n, the steps after it rests. rate, dir, transpose and gen are
 * kept. 0 = done; -1 = refused (ERR says why, naming the token) and the part is exactly as it was. */
int chart_parse(const char *chart, bpart_t *bp, char *err, int errlen);

/* the canonical chart of the part's first len steps: tokens apart by a space, a " | " every 4 steps. A tie shows its
 * note only when it is not the carried one, its accent when it has one; a rest shows nothing (its stored note, accent
 * and slide never play). Returns how many notes lie outside C0..C8 (printed all the same; chart_parse refuses them). */
int chart_print(const bpart_t *bp, char *out, int outlen);
