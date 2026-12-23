/* SPDX-License-Identifier: GPL-3.0-only
 * Host check: a DC offset at the Leslie input, through the DC blocker, must not reach the rotary output.
 * Run: gcc -O2 -Iapp tests/dc_host.c -o dc_host -lm && ./dc_host */
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#define ROT_RAM
#include "eng_rotary.h"
#include "eng_drive.h"
static rot_t r; static int32_t m[32], L[32], R[32];
int main(void)
{
    int32_t dcx = 0, dcy = 0, dce = 0; double s = 0; long n = 0; int32_t mn = 0, mx = 0;
    rot_init(&r); rot_load_tables(); rot_mic(&r,180u); rot_mic_dist(&r,0u); rot_target(&r, rot_inc(672u), rot_inc(600u));
    for (long b = 0; b < 6*44100/32; b++) {
        for (int i = 0; i < 32; i++) {
            int32_t x = 130, y = dr_dcb(x, dcx, dcy, 32768 - DR_DCB, &dce);
            dcx = x; dcy = y; m[i] = y;
        }
        rot_block(&r, m, L, R, 32);
        if (b >= 5*44100/32) for (int i = 0; i < 32; i++) { if (L[i] < mn) mn = L[i]; if (L[i] > mx) mx = L[i]; s += (double)L[i]*L[i]; n++; }
    }
    printf("DC 130 with the blocker, slow Leslie, after 5 s: out L min %d max %d rms %.2f (Q15)\n", mn, mx, sqrt(s/n));
    return 0;
}
