/* SPDX-License-Identifier: GPL-3.0-only
 * Host check of the Leslie (app/eng_rotary.h): levels, stereo difference, speeds and the stop ramp.
 * Run: gcc -O2 -Iapp tests/rot_host.c -o rot_host -lm && ./rot_host */
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#define ROT_RAM
#include "eng_rotary.h"
static rot_t r;
static int32_t m[32], L[32], R[32];
static int bad;
static void run_secs(double secs, double f, double A, double *rmsL, double *rmsR, double *peak, long *lr_diff)
{
    const double fs = 44100.0; long n = (long)(secs * fs), t0 = 0; double sl = 0, sr = 0, pk = 0; long cnt = 0; *lr_diff = 0;
    for (long b = 0; b * 32 < n; b++) {
        for (int i = 0; i < 32; i++) { long t = b * 32 + i; m[i] = (int32_t)(A * sin(2 * M_PI * f * t / fs)); }
        rot_block(&r, m, L, R, 32);
        for (int i = 0; i < 32; i++) {
            if (L[i] != L[i] || abs(L[i]) > 1000000 || abs(R[i]) > 1000000) bad++;
            sl += (double)L[i] * L[i]; sr += (double)R[i] * R[i]; cnt++;
            if (abs(L[i]) > pk) pk = abs(L[i]); if (abs(R[i]) > pk) pk = abs(R[i]);
            if (L[i] != R[i]) (*lr_diff)++;
        }
        (void)t0;
    }
    *rmsL = sqrt(sl / cnt); *rmsR = sqrt(sr / cnt); *peak = pk;
}
int main(void)
{
    double rl, rr, pk; long diff;
    rot_init(&r); rot_load_tables(); rot_mic(&r, 180u); rot_mic_dist(&r, 0u);
    rot_target(&r, rot_inc(672u), rot_inc(600u));          /* slow */
    run_secs(3.0, 1000.0, 8000.0, &rl, &rr, &pk, &diff);
    printf("slow: rms L %.1f R %.1f peak %.0f, L!=R in %ld samples, bad %d\n", rl, rr, pk, diff, bad);
    rot_target(&r, rot_inc(6500u), rot_inc(5955u));        /* fast */
    run_secs(3.0, 1000.0, 8000.0, &rl, &rr, &pk, &diff);
    printf("fast: rms L %.1f R %.1f peak %.0f, L!=R in %ld samples, bad %d\n", rl, rr, pk, diff, bad);
    rot_target(&r, 0u, 0u);                                  /* stop */
    run_secs(6.0, 1000.0, 8000.0, &rl, &rr, &pk, &diff);
    printf("after stop: inc_h %u inc_d %u (0 = stopped), bad %d\n", r.inc_h, r.inc_d, bad);
    return 0;
}
