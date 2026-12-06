/* SPDX-License-Identifier: GPL-3.0-only */
/* The step chart parser and printer: chart.h. */
#include <stdio.h>
#include <string.h>
#include "chart.h"

static const char *const NOTE_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const int LETTER_SEMI[7] = {9, 11, 0, 2, 4, 5, 7};   /* A B C D E F G */

static int chart_fail(char *err, int errlen, const char *fmt, const char *tok)
{
    if (err && errlen > 0)
        snprintf(err, (size_t)errlen, fmt, tok);
    return -1;
}

/* a note's name from P (C2, D#3, G-1...): the MIDI note into *n and P moved past it; 0 = not a note, -1 = out of C0..C8 */
static int chart_note(const char **pp, int *n)
{
    const char *p = *pp;
    int semi, oct, neg = 0, digits = 0;
    if (*p < 'A' || *p > 'G')
        return 0;
    semi = LETTER_SEMI[*p - 'A'];
    p++;
    if (*p == '#') {
        if (semi == 4 || semi == 11)              /* E# and B#: not on the screen (F and C) */
            return 0;
        semi++;
        p++;
    }
    if (*p == '-') {                              /* an octave below 0: C-1 and the like (out of range, and said so) */
        neg = 1;
        p++;
    }
    oct = 0;
    while (*p >= '0' && *p <= '9' && digits < 3) {
        oct = oct * 10 + (*p - '0');
        p++;
        digits++;
    }
    if (!digits)
        return 0;
    *pp = p;
    *n = 12 * ((neg ? -oct : oct) + 1) + semi;
    return *n < CHART_NOTE_MIN || *n > CHART_NOTE_MAX ? -1 : 1;
}

/* one token (NUL-ended, no spaces): into *st (*tie_note: a tie that names its own note); -1 = not a token */
static int chart_token(const char *t, bstep_t *st, int *err_range, int *tie_note)
{
    int accent = 0, slide = 0, n = 0, r, tie = 0;
    const char *p = t;
    *err_range = 0;
    *tie_note = 0;
    st->note = 0;
    if (*p == '.' && !p[1]) {
        st->flags = G_REST;
        return 0;
    }
    if (*p == '-') {
        tie = 1;
        p++;
    }
    if (tie ? (*p >= 'A' && *p <= 'G') : 1) {
        r = chart_note(&p, &n);
        if (r < 0) {
            *err_range = 1;
            return -1;
        }
        if (!r && !tie)
            return -1;
        if (r) {
            st->note = (uint8_t)n;
            *tie_note = tie;
        }
    }
    if (*p == '^') {
        accent = 1;
        p++;
    }
    if (*p == '~') {
        slide = 1;
        p++;
    }
    if (*p)
        return -1;
    st->flags = (uint8_t)((tie ? G_TIE : G_NOTE) | (accent ? BS_ACCENT : 0) | (slide ? BS_SLIDE : 0));
    return 0;
}

int chart_parse(const char *chart, bpart_t *bp, char *err, int errlen)
{
    bstep_t tmp[NSTEPS];
    uint8_t own[NSTEPS];                         /* a tie that names its own note */
    int n = 0, i, any_note = 0, last = 0, run;
    const char *s = chart;
    memset(tmp, 0, sizeof tmp);
    memset(own, 0, sizeof own);
    for (;;) {
        char tok[24];
        int len = 0, range, tn;
        while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n' || *s == '|')
            s++;
        if (!*s)
            break;
        while (s[len] && s[len] != ' ' && s[len] != '\t' && s[len] != '\r' && s[len] != '\n' && s[len] != '|')
            len++;
        snprintf(tok, sizeof tok, "%.*s", len, s);
        s += len;
        if (n >= NSTEPS)
            return chart_fail(err, errlen, "more than 64 steps (at '%s')", tok);
        if (chart_token(tok, &tmp[n], &range, &tn) < 0)
            return chart_fail(err, errlen, range ? "note out of range C0..C8: '%s'" : "bad step '%s'", tok);
        own[n] = (uint8_t)tn;
        if (bstep_gate(&tmp[n]) == G_NOTE)
            any_note = 1, last = tmp[n].note;
        n++;
    }
    if (!n)
        return chart_fail(err, errlen, "no steps%s", "");
    run = last;                                  /* a tie or a rest carries the note before it (the first: the chart's last) */
    for (i = 0; i < n; i++) {
        int g = bstep_gate(&tmp[i]);
        if (g == G_NOTE)
            run = tmp[i].note;
        else if (g == G_TIE && own[i])
            ;                                    /* its own note: what plays when it starts with nothing sounding */
        else if (g == G_TIE && !any_note)
            return chart_fail(err, errlen, "a tie with no note to hold%s", "");
        else
            tmp[i].note = (uint8_t)(any_note ? run : bp->step[i].note);
    }
    for (i = n; i < NSTEPS; i++)                 /* past the end: rests that keep the part's note, so a line made longer
                                                  * on the panel does not play note 0 */
        tmp[i].note = bp->step[i].note;
    memcpy(bp->step, tmp, sizeof tmp);
    bp->len = (uint8_t)n;
    return 0;
}

int chart_print(const bpart_t *bp, char *out, int outlen)
{
    int i, bad = 0, o = 0, len = bp->len < 1 ? 1 : bp->len > NSTEPS ? NSTEPS : bp->len, any_note = 0, run = 0;
    for (i = 0; i < len; i++)                    /* the note a tie carries: as chart_parse gives it */
        if (bstep_gate(&bp->step[i]) == G_NOTE)
            any_note = 1, run = bp->step[i].note;
    for (i = 0; i < len; i++) {
        const bstep_t *st = &bp->step[i];
        char tok[24];
        int g = bstep_gate(st), n = st->note;
        if (i)
            o += snprintf(out + o, (size_t)(outlen > o ? outlen - o : 0), i % 4 ? " " : " | ");
        if (g == G_REST) {
            snprintf(tok, sizeof tok, ".");
        } else {
            int named = g == G_NOTE || !any_note || n != run;   /* a tie names its note when it is not the carried one */
            if (g == G_NOTE)
                run = n;
            if (named && (n < CHART_NOTE_MIN || n > CHART_NOTE_MAX))
                bad++;
            char *q = tok;
            if (g == G_TIE)
                *q++ = '-';
            if (named)
                q += snprintf(q, 8, "%s%d", NOTE_NAME[n % 12], n / 12 - 1);
            if (st->flags & BS_ACCENT)
                *q++ = '^';
            if (st->flags & BS_SLIDE)
                *q++ = '~';
            *q = 0;
        }
        o += snprintf(out + o, (size_t)(outlen > o ? outlen - o : 0), "%s", tok);
    }
    return bad;
}
