/* SPDX-License-Identifier: GPL-3.0-only
 * Host test: OrganVave's integer drive and equaliser against rv_dsp.h's float versions on a pedal's input
 * (hiss, hum, a played note). Build: gcc -O2 -o noise_host tests/noise_host.c -lm */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../app/eng_drive.h"
#include "../app/rv_dsp.h"
#define FS 44100
static double gauss(void){ double u=(rand()+1.0)/(RAND_MAX+2.0), v=(rand()+1.0)/(RAND_MAX+2.0); return sqrt(-2*log(u))*cos(2*M_PI*v); }
static double db(double x){ return 20*log10(x+1e-12); }
/* input: noise rms (dBFS) + hum 60 Hz (dBFS peak) + sine 440 (dBFS peak) ; 24-bit */
static void gen(int32_t *x, int n, double nz, double hum, double sine, long t0){
  for(int i=0;i<n;i++){ double t=(t0+i)/(double)FS;
    double v = pow(10,nz/20)*gauss() + pow(10,hum/20)*sin(2*M_PI*60*t) + pow(10,sine/20)*sin(2*M_PI*440*t);
    x[i]=(int32_t)lrint(v*8388608.0); } }
static void drive_test(const char *lab, double nz, double hum, double sine){
  dr_t di; rvd_t df; dr_init(&di); dr_user(&di,2u,100u,4u); rvd_init(&df); rvd_gain(&df,100u);
  int32_t in[128], xq[128], oi[128], of[128]; double ei=0,ef=0,ed=0; long c=0; double pki=0,pkf=0;
  srand(1);
  for(int b=0;b<3000;b++){ gen(in,128,nz,hum,sine,(long)b*128);
    for(int i=0;i<128;i++) xq[i]=(in[i]+512)>>10;
    dr_run_ex(&di,xq,oi,128); rvd_run(&df,in,1,of,128);
    if(b>=500) for(int i=0;i<128;i++){ double a=oi[i]/32768.0*2, f=of[i]/32768.0*2; /* x2: K3 max */
      ei+=a*a; ef+=f*f; ed+=(a-f)*(a-f); c++; if(fabs(a)>pki)pki=fabs(a); if(fabs(f)>pkf)pkf=fabs(f);} }
  printf("DRIVE %-34s int: rms %6.1f pk %6.1f | float: rms %6.1f pk %6.1f | int-float diff rms %6.1f dBFS\n",
    lab, db(sqrt(ei/c)),db(pki), db(sqrt(ef/c)),db(pkf), db(sqrt(ed/c)));
}
static void eq_test(const char *lab, double nz, double hum, double sine, int ldb, int hdb){
  eq_t ei; rve_t ef; eq_init(&ei); eq_set(&ei,eq_byte(ldb),0,0,eq_byte(hdb)); rve_init(&ef); rve_set(&ef,ldb,hdb);
  int32_t in[128], al[128], ar[128], bl[128], br[128]; double ei2=0,ef2=0,ed=0,pki=0,pkf=0; long c=0;
  srand(2);
  for(int b=0;b<3000;b++){ gen(in,128,nz,hum,sine,(long)b*128);
    for(int i=0;i<128;i++){ al[i]=ar[i]=bl[i]=br[i]=(in[i]+128)>>8; }
    eq_block(&ei,al,ar,128); rve_block(&ef,bl,br,128);
    if(b>=500) for(int i=0;i<128;i++){ double a=al[i]/32768.0*2, f=bl[i]/32768.0*2;
      ei2+=a*a; ef2+=f*f; ed+=(a-f)*(a-f); c++; if(fabs(a)>pki)pki=fabs(a); if(fabs(f)>pkf)pkf=fabs(f);} }
  printf("EQ    %-34s int: rms %6.1f pk %6.1f | float: rms %6.1f pk %6.1f | int-float diff rms %6.1f dBFS\n",
    lab, db(sqrt(ei2/c)),db(pki), db(sqrt(ef2/c)),db(pkf), db(sqrt(ed/c)));
}
int main(void){
  printf("(output dBFS with K3 at max, +6 dB; K1 = 10.0; EQ +11 dB / +11 dB)\n");
  drive_test("silence", -300,-300,-300);
  drive_test("hiss -98", -98,-300,-300);
  drive_test("hiss -98 + hum -80 (inaudible)", -98,-80,-300);
  drive_test("hiss -98 + hum -70", -98,-70,-300);
  drive_test("playing: sine -20", -98,-80,-20);
  eq_test("silence", -300,-300,-300,11,11);
  eq_test("hiss -98", -98,-300,-300,11,11);
  eq_test("hiss -98 + hum -80", -98,-80,-300,11,11);
  eq_test("playing: sine -20", -98,-80,-20,11,11);
  return 0; }
