/* SPDX-License-Identifier: GPL-3.0-only
 * Host check of the whole chain (drive, Leslie, EQ) on silence and 1 LSB noise. Output must stay 0.
 * Run: gcc -O2 -Iapp tests/chain_host.c -o chain_host -lm && ./chain_host */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#define ROT_RAM
#include "eng_eq.h"
#include "eng_drive.h"
#include "eng_rotary.h"
#define N 128
#define QUIET 8
#define IDLE (1500u*32u)
static dr_t drl, drr; static eq_t eq; static rot_t rot;
static int32_t rel[N], rer[N], xl[N], xr[N], mono[N], ol[N], orr[N], dcx, dcy, dce;
static uint32_t quiet; static int drive_on, eq_on;
/* the same chain as app/main.c's app_audio (bypass off), on int32 24-bit input */
static void chain(const int32_t *in, int32_t *out, int32_t master) {
    int i;
    if (drive_on) { for (i=0;i<N;i++){ xl[i]=(in[i]+512)>>10; xr[i]=(in[i]+512)>>10; } dr_run_ex(&drl, xl, rel, N); dr_run_ex(&drr, xr, rer, N); }
    else { for (i=0;i<N;i++){ rel[i]=(in[i]+128)>>8; rer[i]=(in[i]+128)>>8; } }
    { int32_t pk=0; for (i=0;i<N;i++){ int32_t m=(rel[i]+rer[i])>>1; m=m>32767?32767:m<-32768?-32768:m; int32_t x=m; m=dr_dcb(m,dcx,dcy,32768-DR_DCB,&dce); dcx=x; dcy=m; mono[i]=m>32767?32767:m<-32768?-32768:m; if(abs(mono[i])>pk)pk=abs(mono[i]); }
      if (pk>=QUIET) quiet=0; else if (quiet<IDLE){ quiet+=N; if(quiet>=IDLE){ rot_flush(&rot); eq_clear(&eq);} } }
    for (int k=0;k<N;k+=32) rot_block(&rot, mono+k, ol+k, orr+k, 32);
    for (i=0;i<N;i++){ rel[i]=ol[i]; rer[i]=orr[i]; }
    if (eq_on) eq_block(&eq, rel, rer, N);
    for (i=0;i<N;i++){ int32_t l=rel[i]*256, r=rer[i]*256; l=l>8388607?8388607:l<-8388608?-8388608:l; r=r>8388607?8388607:r<-8388608?-8388608:r; out[2*i]=(int32_t)(((int64_t)l*master)>>10); out[2*i+1]=(int32_t)(((int64_t)r*master)>>10); }
}
static void run(const char *name, int dron, int eqon, int mode) {
    static int32_t in[2*N], out[2*N];
    double s=0; long n=0; int32_t pk=0;
    dr_init(&drl); dr_init(&drr); dr_user(&drl,2,50,4); dr_user(&drr,2,50,4); eq_init(&eq); eq_set(&eq, eqon?eq_byte(6):0, 0, 0, 0); eq_on=eqon; drive_on=dron;
    rot_init(&rot); rot_load_tables(); rot_mic(&rot,180u); rot_mic_dist(&rot,0u); rot_target(&rot, rot_inc(672u), rot_inc(600u));
    dcx=dcy=dce=0; quiet=0;
    for (long b=0; b<4*44100/N; b++) {
        for (int i=0;i<N;i++){
            int32_t v = 0;
            if (mode==1) v = (rand()%3)-1;        /* +-1 LSB of 24 bits */
            if (mode==2) v = 40000;               /* DC: 40000 of 2^23 (0.5%) */
            in[2*i]=in[2*i+1]=v; }
        chain(in, out, 1024);
        if (b > 3*44100/N) for (int i=0;i<2*N;i++){ s+=(double)out[i]*out[i]; n++; if(abs(out[i])>pk)pk=abs(out[i]); }
    }
    printf("%-34s rms %.3f peak %d (24-bit)\n", name, sqrt(s/n), pk);
}
int main(void){
    run("silence, drive off, eq flat", 0, 0, 0);
    run("1 LSB noise, drive off, eq flat", 0, 0, 1);
    run("DC 0.5%, drive off, eq flat", 0, 0, 2);
    run("silence, drive on, eq flat", 1, 0, 0);
    run("1 LSB noise, drive on, eq flat", 1, 0, 1);
    run("silence, drive off, bass +6", 0, 1, 0);
    return 0;
}
