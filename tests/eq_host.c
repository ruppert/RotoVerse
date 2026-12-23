/* SPDX-License-Identifier: GPL-3.0-only
 * Host check of the equaliser (app/eng_eq.h): the shelves against their analytic response.
 * Run: gcc -O2 -Iapp tests/eq_host.c -o eq_host -lm && ./eq_host
 * Amplitude stays under the equaliser clamp (+-300000 in Q15); at a higher level the state clamp cuts the boost. */
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "eng_eq.h"
static double run(uint32_t low, uint32_t high, double f)
{
    static eq_t e; static int32_t l[128], r[128];
    const double fs = 44118.0, A = 40000.0;
    double in2 = 0, out2 = 0; long n = 0, blocks = 400;
    eq_init(&e); eq_set(&e, low, 0, 0, high);
    for (long b = 0; b < blocks; b++) {
        for (int i = 0; i < 128; i++) { long t = b * 128 + i; l[i] = r[i] = (int32_t)(A * sin(2 * M_PI * f * t / fs)); }
        eq_block(&e, l, r, 128);
        if (b >= blocks / 2)
            for (int i = 0; i < 128; i++) { long t = b * 128 + i; double x = A * sin(2 * M_PI * f * t / fs); in2 += x * x; out2 += (double)l[i] * l[i]; n++; }
    }
    return 10 * log10(out2 / in2);
}
int main(void)
{
    double fb[] = {30, 60, 100, 200}, ft[] = {2000, 4000, 8000, 12000, 16000};
    for (int i = 0; i < 4; i++) printf("bass +12 @%5.0f Hz: %+6.2f dB\n", fb[i], run(eq_byte(12), 0, fb[i]));
    for (int i = 0; i < 5; i++) printf("treble +12 @%5.0f Hz: %+6.2f dB\n", ft[i], run(0, eq_byte(12), ft[i]));
    return 0;
}
