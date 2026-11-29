/* SPDX-License-Identifier: GPL-3.0-only */
/* The 303's oscillator edge and filter, shared by the 303 (bass303.c) and the voices built from it
 * (stab.c): the polyBLEP residual, and Open303's TeeBeeFilter in its TB_303 mode (rosic_TeeBeeFilter.h,
 * Robin Schmidt, MIT; coefficients by mystran & kunn). See bass303.h for the port.
 *
 * The filter is macros, so it compiles as if written where it is used: moving it here left the 303's
 * firmware code the same to the byte (as functions, even inlined, the compiler allocated its ladder's
 * registers differently). Each is one statement (do ... while (0)): safe after an if without braces. */
#pragma once

/* polyBLEP residual for a unit (2-high) step at phase 0, t in [0, 1), dt = increment. The
 * divides happen only on the two samples per period next to the step. */
static inline float blep(float t, float dt)
{
    float x;
    if (t < dt) {
        x = t / dt;
        return x + x - x * x - 1.0f;
    }
    if (t > 1.0f - dt) {
        x = (t - 1.0f) / dt;
        return x * x + x + x + 1.0f;
    }
    return 0.0f;
}

/* TeeBeeFilter::calculateCoefficientsApprox4, TB_303 branch only (the a1 polynomial it computes first is
 * overwritten there, so it is skipped): at cutoff FC Hz and sample rate FSO_, the pole's N_B0, the feedback
 * N_K (scaled by the resonance R, 0..1, already skewed) and the output gain N_G2, all float lvalues; FX is a
 * float lvalue for the working value */
#define TB_COEFFS(FC, FSO_, R, FX, N_B0, N_K, N_G2)                                                            \
    do {                                                                                                       \
        FX = (FC) * (0.707106781f / (FSO_));                                                                   \
        N_B0 = (0.00045522346f + 6.1922189f * FX) / (1.0f + 12.358354f * FX + 4.4156345f * (FX * FX));         \
        N_K = FX * (FX * (FX * (FX * (FX * (FX + 7198.6997f) - 5837.7917f) - 476.47308f) + 614.95611f) + 213.87126f) + 16.998792f; \
        N_G2 = 2.0f * ((N_K * (1.0f / 17.0f) - 1.0f) * (R) + 1.0f) * (1.0f + (R));                             \
        N_K *= (R);                                                                                            \
    } while (0)

/* One sample of the ladder, its feedback through a one-pole highpass: IN filtered into OUT. It works on the
 * caller's locals, by these names: the coefficients f_b0, k, g2, the highpass fb_b0, fb_a1, and the state
 * y1..y4, fbx, fby. */
#define TB_LADDER_STEP(IN, OUT)                                                                                \
    do {                                                                                                       \
        float t = k * y4;                                   /* feedback through the highpass */                \
        fby = fb_b0 * (t - fbx) + fb_a1 * fby;                                                                 \
        fbx = t;                                                                                               \
        t = (IN) - fby;                                                                                        \
        y1 += 2.0f * f_b0 * (t - y1 + y2);                                                                     \
        y2 += f_b0 * (y1 - 2.0f * y2 + y3);                                                                    \
        y3 += f_b0 * (y2 - 2.0f * y3 + y4);                                                                    \
        y4 += f_b0 * (y3 - 2.0f * y4);                                                                         \
        OUT = g2 * y4;                                                                                         \
    } while (0)
