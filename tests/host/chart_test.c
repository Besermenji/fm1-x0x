/* SPDX-License-Identifier: GPL-3.0-only */
/* host/chart.c: the step chart. Every token kind, "|" ignored, the note a tie or a rest carries, the steps after
 * len cleared, the refusals (each leaving the part as it was), and parse -> print -> parse on random charts of
 * every length 1..64. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../host/chart.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint32_t rs = 12345u;
static uint32_t rnd(void) { rs = rs * 1664525u + 1013904223u; return rs >> 8; }

static void tokens(void)
{
    bpart_t bp;
    char err[80];
    memset(&bp, 0xA5, sizeof bp);
    bp.rate = RATE_32, bp.transpose = 30, bp.dir = DIR_REV, bp.gen.seed = 77;
    CHECK(!chart_parse("C2 C2^ D#3~ G1^~ - -~ . C8 | C0", &bp, err, sizeof err), "parse: %s", err);
    CHECK(bp.len == 9, "len %d", bp.len);
    CHECK(bp.step[0].note == 36 && bp.step[0].flags == G_NOTE, "C2");
    CHECK(bp.step[1].note == 36 && bp.step[1].flags == (G_NOTE | BS_ACCENT), "C2^");
    CHECK(bp.step[2].note == 51 && bp.step[2].flags == (G_NOTE | BS_SLIDE), "D#3~");
    CHECK(bp.step[3].note == 31 && bp.step[3].flags == (G_NOTE | BS_ACCENT | BS_SLIDE), "G1^~");
    CHECK(bp.step[4].flags == G_TIE && bp.step[4].note == 31, "tie carries G1");
    CHECK(bp.step[5].flags == (G_TIE | BS_SLIDE), "tie slide");
    CHECK(bp.step[6].flags == G_REST && bp.step[6].note == 31, "rest carries G1");
    CHECK(bp.step[7].note == 108 && bp.step[8].note == 12, "C8 C0");
    CHECK(bp.step[9].flags == 0 && bp.step[63].flags == 0 && bp.step[63].note == 0xA5, "after len: rests, their notes kept");
    CHECK(bp.rate == RATE_32 && bp.transpose == 30 && bp.dir == DIR_REV && bp.gen.seed == 77, "other fields kept");
    CHECK(!chart_parse("- . C3", &bp, err, sizeof err) && bp.step[0].note == 48 && bp.step[1].note == 48,
          "leading tie / rest take the chart's last note");
    CHECK(!chart_parse(". . .", &bp, err, sizeof err) && bp.len == 3 && bp.step[0].note == 48, "all rests: the notes kept");
    CHECK(!chart_parse("C2|D2|E2", &bp, err, sizeof err) && bp.len == 3, "bar marks without spaces");
}

static void refusals(void)
{
    static const char *const BAD[] = {"", "  | ", "H2", "C", "C2^^", "C2~^", "C#", "Db2", "E#2", "C-1", "C9", "B-2", "C2 x", "-C9", "-^C2", "-E#2", "-C", "-E2~^", "-E2^^", "--", "-.",
                                      "..", ".~", "- -", "-  ~", "C2^~~", "c2", "C2 C2 -x", "10"};
    int i;
    bpart_t bp, keep;
    char err[80], big[400] = "";
    memset(&bp, 0, sizeof bp);
    chart_parse("C2 D2 E2", &bp, err, sizeof err);
    keep = bp;
    for (i = 0; i < (int)(sizeof BAD / sizeof BAD[0]); i++) {
        err[0] = 0;
        CHECK(chart_parse(BAD[i], &bp, err, sizeof err) < 0 && err[0], "refuse '%s'", BAD[i]);
        CHECK(!memcmp(&bp, &keep, sizeof bp), "'%s' changed the part", BAD[i]);
    }
    CHECK(chart_parse("- -", &bp, err, sizeof err) < 0 && strstr(err, "tie"), "ties alone: %s", err);
    CHECK(chart_parse("C2 H2", &bp, err, sizeof err) < 0 && strstr(err, "H2"), "token named: %s", err);
    CHECK(chart_parse("C9", &bp, err, sizeof err) < 0 && strstr(err, "range"), "range: %s", err);
    for (i = 0; i < 65; i++)
        strcat(big, ". ");
    CHECK(chart_parse(big, &bp, err, sizeof err) < 0 && strstr(err, "64"), "65 steps: %s", err);
    big[128] = 0;                                              /* 64 tokens */
    CHECK(!chart_parse(big, &bp, err, sizeof err) && bp.len == 64, "64 steps");
}

static void same_steps(const bpart_t *a, const bpart_t *b, const char *what)
{
    int i;
    CHECK(a->len == b->len, "%s: len %d vs %d", what, a->len, b->len);
    for (i = 0; i < NSTEPS; i++)
        CHECK(a->step[i].note == b->step[i].note && a->step[i].flags == b->step[i].flags, "%s: step %d", what, i);
}

/* a tie that plays on its own (nothing sounding) is a note of its own: its note and accent must survive print and parse */
static void tienotes(void)
{
    bpart_t bp, b2;
    char err[80], out[CHART_MAXLEN];
    memset(&bp, 0, sizeof bp);
    bp.len = 4;
    bp.step[0].note = 36, bp.step[0].flags = G_NOTE;
    bp.step[1].note = 40, bp.step[1].flags = G_TIE | BS_ACCENT;      /* a panel step turned from E2 to TIE, accented */
    bp.step[2].note = 36, bp.step[2].flags = G_TIE;                  /* the carried note: plain "-" */
    bp.step[3].note = 43, bp.step[3].flags = G_TIE | BS_SLIDE;
    CHECK(chart_print(&bp, out, sizeof out) == 0 && !strcmp(out, "C2 -E2^ - -G2~"), "tie notes shown: %s", out);
    memset(&b2, 0, sizeof b2);
    CHECK(!chart_parse(out, &b2, err, sizeof err), "reparse: %s", err);
    same_steps(&bp, &b2, "tie round trip");
    CHECK(!chart_parse("- -E2 -^ -~ -E2^~ | . C3", &b2, err, sizeof err), "tie forms: %s", err);
    CHECK(b2.step[0].note == 48 && b2.step[0].flags == G_TIE, "- carries the chart's last note");
    CHECK(b2.step[1].note == 40 && b2.step[1].flags == G_TIE, "-E2");
    CHECK(b2.step[2].note == 48 && b2.step[2].flags == (G_TIE | BS_ACCENT), "-^");
    CHECK(b2.step[3].flags == (G_TIE | BS_SLIDE), "-~");
    CHECK(b2.step[4].note == 40 && b2.step[4].flags == (G_TIE | BS_ACCENT | BS_SLIDE), "-E2^~");
    CHECK(!chart_parse("-E2 -G2 .", &b2, err, sizeof err) && b2.step[0].note == 40 && b2.step[1].note == 43,
          "ties that all name their notes need no note step");
    CHECK(chart_parse("- -E2^ -", &b2, err, sizeof err) < 0 && strstr(err, "tie"), "an unnamed tie with no note step: %s", err);
}

static void print_one(void)
{
    bpart_t bp;
    char err[80], out[CHART_MAXLEN];
    memset(&bp, 0, sizeof bp);
    chart_parse("C2 C2^ . D#2~ F2 - . C3^ C2 . C2 . G1~ C2 - -~", &bp, err, sizeof err);
    CHECK(chart_print(&bp, out, sizeof out) == 0, "print in range");
    CHECK(!strcmp(out, "C2 C2^ . D#2~ | F2 - . C3^ | C2 . C2 . | G1~ C2 - -~"), "canonical: %s", out);
    bp.step[0].note = 5;
    CHECK(chart_print(&bp, out, sizeof out) == 1, "a note outside C0..C8 is counted");
}

static void roundtrip(void)
{
    static const char *const TOK[] = {".", "-", "-~", "-^", "-^~", "-E2", "-G#3^", "-C0~", "C2", "C2^", "C2~", "C2^~", "G#1", "A3^", "B4~", "C0", "C8"};
    int n, k, round;
    for (n = 1; n <= 64; n++)
        for (round = 0; round < 8; round++) {
            char chart[CHART_MAXLEN] = "C3 ", out[CHART_MAXLEN], err[80];
            bpart_t a, b;
            strcat(chart, "");
            for (k = 1; k < n; k++) {
                strcat(chart, TOK[rnd() % (sizeof TOK / sizeof TOK[0])]);
                strcat(chart, " ");
            }
            if (n == 1)
                strcpy(chart, "C3");
            memset(&a, 0, sizeof a), memset(&b, 0, sizeof b);
            CHECK(!chart_parse(chart, &a, err, sizeof err), "parse '%s': %s", chart, err);
            chart_print(&a, out, sizeof out);
            CHECK(!chart_parse(out, &b, err, sizeof err), "reparse '%s': %s", out, err);
            same_steps(&a, &b, out);
            {
                char again[CHART_MAXLEN];
                chart_print(&b, again, sizeof again);
                CHECK(!strcmp(out, again), "print not stable: '%s' vs '%s'", out, again);
            }
        }
}

int main(void)
{
    tokens();
    refusals();
    print_one();
    tienotes();
    roundtrip();
    if (!fails)
        printf("chart: ok\n");
    return fails ? 1 : 0;
}
