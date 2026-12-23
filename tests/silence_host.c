/* SPDX-License-Identifier: GPL-3.0-only
 * Host check: after a sine, silence must leave the drive, the Leslie and the EQ silent once the quiet flush has run.
 * Run: gcc -O2 -Iapp tests/silence_host.c -o silence_host -lm && ./silence_host */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#define ROT_RAM
#include "eng_rotary.h"
#include "eng_eq.h"
#include "eng_drive.h"
static rot_t r; static eq_t e; static dr_t d;
static int32_t x[128], y[128], l[128], rr[128], m[128];
/* peak and rms of the last block, after a loud burst then silence for a while */
static void report(const char *name, int32_t *buf, int n) { double s=0; int p=0; for (int i=0;i<n;i++){ s+= (double)buf[i]*buf[i]; if (abs(buf[i])>p) p=abs(buf[i]); } printf("%-22s rms %.2f peak %d\n", name, sqrt(s/n), p); }
int main(void)
{
    rot_init(&r); rot_load_tables(); rot_mic(&r,180u); rot_mic_dist(&r,0u); rot_target(&r, rot_inc(672u), rot_inc(600u));
    eq_init(&e); eq_set(&e, eq_byte(6), 0, 0, eq_byte(6));
    dr_init(&d); dr_user(&d, 2, 30, 4);
    /* 1 s of sine at 1 kHz, then 4 s of silence */
    for (long b = 0; b < 4 * 44100 / 128; b++) {
        for (int i = 0; i < 128; i++) { long t = b*128+i; x[i] = b < 344 ? (int32_t)(8000 * sin(2*M_PI*1000*t/44100.0)) : 0; }
        dr_run_ex(&d, x, y, 128);
        for (int i = 0; i < 128; i++) m[i] = y[i];
        for (int i = 0; i < 128; i += 32) rot_block(&r, m+i, l+i, rr+i, 32);
        eq_block(&e, l, rr, 128);
        { static uint32_t q; int32_t pk = 0; for (int i = 0; i < 128; i++) { if (abs(y[i]) > pk) pk = abs(y[i]); } if (pk >= 8) q = 0; else if (q < 1500u*32u) { q += 128; if (q >= 1500u*32u) { rot_flush(&r); eq_clear(&e); printf("flush at block %ld\n", b); } } }
        if (b == 343) printf("-- end of sine --\n");
        if (b == 344 + 10) { report("drive out (silence)", y, 128); report("leslie L (silence)", l, 128); report("eq L (silence)", l, 128); }
        if (b == 4*44100/128 - 1) { report("drive out, 4 s later", y, 128); report("leslie L, 4 s later", l, 128); report("eq L, 4 s later", l, 128); }
    }
    return 0;
}
