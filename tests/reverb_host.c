/* SPDX-License-Identifier: GPL-3.0-only
 * Host test for app/rv_reverb.h: the tail decays, reaches exact silence after rounding, the two sides differ, and the
 * level at the send's full scale. Build: gcc -std=gnu11 -O2 -Iapp -o reverb_host tests/reverb_host.c -lm */
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "rv_reverb.h"

#define FS 44100
static double db(double x) { return 20.0 * log10(x + 1e-30); }

int main(void)
{
    static rvr_t r;
    static float wl[FS * 12], wr[FS * 12];
    uint32_t n = FS * 12, i;
    int fail = 0;

    /* 1. impulse: the tail's level in 1 s steps, and the first sample it is exact zero (after rounding) */
    rvr_init(&r);
    rvr_send(&r, 1.0f);
    for (i = 0; i < n; i++) {
        float x = i == 0 ? 32768.0f : 0.0f;
        rvr_sample(&r, x, &wl[i], &wr[i]);
    }
    printf("impulse (send 1.0), wet L/R level per second:\n");
    for (i = 0; i < 12; i++) {
        double s = 0, q = 0; uint32_t k;
        for (k = i * FS; k < (i + 1) * FS; k++) { s += (double)wl[k] * wl[k]; q += (double)wr[k] * wr[k]; }
        printf("  %2u s  L %7.1f dBFS  R %7.1f dBFS\n", i, db(sqrt(s / FS) / 32768.0), db(sqrt(q / FS) / 32768.0));
    }
    /* the RT60 from the Schroeder energy decay of the left wet */
    {
        double e = 0, edc[FS * 12];
        for (i = n; i-- > 0;) { e += (double)wl[i] * wl[i]; edc[i] = e; }
        double t60 = 0;
        for (i = 0; i < n; i++) if (edc[i] < edc[0] * 1e-6) { t60 = (double)i / FS * 2.0; break; }  /* -60 dB of energy = 1e-6 */
        printf("RT60 (Schroeder, left): %.2f s\n", t60);
        if (t60 < 0.5 || t60 > 6.0) { printf("FAIL: RT60 out of range\n"); fail = 1; }
    }
    /* the tail is exact silence well before the end (rounded to Q15 integers, as the firmware does) */
    {
        uint32_t last = 0;
        for (i = 0; i < n; i++) if (lrintf(wl[i]) != 0 || lrintf(wr[i]) != 0) last = i;
        printf("last non-zero sample (Q15, rounded): %.2f s of %.2f s\n", (double)last / FS, (double)n / FS);
        if (last + FS > n) { printf("FAIL: the tail never rounds to zero\n"); fail = 1; }
        for (i = n - FS; i < n; i++) if (wl[i] != 0.0f && (lrintf(wl[i]) != 0)) { printf("FAIL: residue at the end\n"); fail = 1; break; }
    }
    /* 2. stereo: the sides are not the same */
    {
        double d = 0, s = 0;
        for (i = 0; i < FS; i++) { d += (double)(wl[i] - wr[i]) * (wl[i] - wr[i]); s += (double)wl[i] * wl[i]; }
        printf("L vs R difference: %.1f dB below the left\n", db(sqrt(d / s)));
    }
    /* 3. a 1 kHz tone at 0 dBFS (Q15 1.0) into the reverb: the wet level after the build-up (steady state, the last second
     * of 3 s), against the dry level */
    {
        static rvr_t t; double dry = 0, wet = 0; uint32_t m = FS * 3;
        rvr_init(&t);
        rvr_send(&t, 1.0f);
        for (i = 0; i < m; i++) {
            float x = 32768.0f * (float)sin(2.0 * M_PI * 1000.0 * i / FS);
            float a, b;
            rvr_sample(&t, x, &a, &b);
            if (i >= m - FS) { dry += (double)x * x; wet += (double)a * a; }
        }
        printf("1 kHz at 0 dBFS, send 1.0: wet %.1f dB re the dry input\n", db(sqrt(wet / dry)));
    }
    printf(fail ? "reverb_host: FAILED\n" : "reverb_host: all passed\n");
    return fail;
}
