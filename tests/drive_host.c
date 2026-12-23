/* SPDX-License-Identifier: GPL-3.0-only
 * Host check of the overdrive (app/eng_drive.h, TUBE DRIVE): silence, gain steps, clamp.
 * Run: gcc -O2 -Iapp tests/drive_host.c -o drive_host -lm && ./drive_host */
#include <stdio.h>
#include <math.h>
#include "eng_drive.h"
/* RMS (Q15) of the drive's output for a sine at amplitude A (Q13) and gain tenths g */
static double run(uint32_t g, double A, double f, int *bad, double *dcout)
{
    static dr_t d; static int32_t x[128], y[128];
    const double fs = 44118.0; double s2 = 0, dc = 0; long n = 0;
    dr_init(&d); dr_user(&d, 2, g, 4);
    for (long b = 0; b < 300; b++) {
        for (int i = 0; i < 128; i++) { long t = b * 128 + i; x[i] = (int32_t)(A * sin(2 * M_PI * f * t / fs)); }
        dr_run_ex(&d, x, y, 128);
        if (b >= 150)
            for (int i = 0; i < 128; i++) { if (y[i] > 131072 || y[i] < -131072) (*bad)++; s2 += (double)y[i] * y[i]; dc += y[i]; n++; }
    }
    *dcout = dc / n;
    return sqrt(s2 / n);
}
int main(void)
{
    int bad = 0; double dc, r;
    r = run(10, 0.0, 440, &bad, &dc); printf("silence in: rms %.3f dc %.3f\n", r, dc);
    for (uint32_t g = 1; g <= 100; g *= 10) { r = run(g, 800.0, 440, &bad, &dc); printf("gain %4.1f, 0.1 FS in: out rms %.1f (Q15), dc %.2f\n", g / 10.0, r, dc); }
    r = run(100, 8000.0, 440, &bad, &dc); printf("gain 10.0, hot in: out rms %.1f, dc %.2f\n", r, dc);
    printf("out of the 4.0 clamp: %d samples\n", bad);
    return 0;
}
