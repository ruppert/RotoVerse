/* SPDX-License-Identifier: GPL-3.0-only
 * RotoVerse: the overdrive and the equaliser in single precision.
 *
 * OrganVave's engines (eng_drive.h, eng_eq.h) are integer code written for a synthesised organ, whose silence is an exact 0
 * and whose level is always high. On a pedal input they make noise:
 *   - the drive takes Q13 and shifts it to Q12 inside: an input step of 2048 (24-bit LSB), about -72 dBFS. The input's own
 *     hiss and hum cross that step now and then and the gain (up to +29 dB with the master) turns each crossing into a
 *     step of about -43 dBFS at the output: a constant digital crackle that follows K1.
 *   - the equaliser's low shelf at 120 Hz has Q14 coefficients and Q3 states; its feedback amplifies its own rounding about
 *     8000 times at low frequencies: a sub-bass rumble of a few hundred LSB (Q15) that comes and goes.
 * Here both run in float (the AC79 has an FPU) with OrganVave's tables, so the curves and the responses are the same and
 * there is no rounding floor. Samples in and out are Q15 integers for the rest of the chain (the drive takes the 24-bit
 * input directly). */
#ifndef RV_DSP_H
#define RV_DSP_H
#include "eng_drive.h"                 /* OrganVave's tables (DR_*, EQ_*), included once through its engines */

/* ---- overdrive: OrganVave's TUBE DRIVE (dr_chain, type 0) ----
 * the units are OrganVave's (Q12 into the shaper, Q15 out) but held in float */
typedef struct {
    float hc, ig, trim;                 /* high-pass coefficient, pre-gain, output trim (as plain factors) */
    float hx, hy, bx, by;               /* high-pass and DC blocker states */
} rvd_t;

static inline float rvd_ws(float x)    /* DR_WS[0], x in Q12 units (+-8 at +-32768), linear interpolation, out Q15 units */
{
    float u = x + 32768.0f;
    int32_t i;
    float f, a, b;
    if (u < 0.0f)
        u = 0.0f;
    i = (int32_t)(u * (1.0f / 128.0f));
    if (i > 511)
        i = 511;
    f = u * (1.0f / 128.0f) - (float)i;
    a = (float)DR_WS[0][i];
    b = (float)DR_WS[0][i < 511 ? i + 1 : 511];
    return a + (b - a) * f;
}

static void rvd_init(rvd_t *d)
{
    d->hc = (float)DR_HP[0] * (1.0f / 32768.0f);
    d->ig = (float)DR_PRE[0][1] * (1.0f / 1024.0f);
    d->trim = 1.0f;
    d->hx = d->hy = d->bx = d->by = 0.0f;
}

/* gain 1..100 (tenths: 0.1 .. 10.0), output 0 dB: the same pre-gain and trim as dr_user for TUBE DRIVE */
static void rvd_gain(rvd_t *d, uint32_t gain)
{
    uint32_t g = gain < 1u ? 1u : gain > 100u ? 100u : gain;
    d->ig = (float)DR_PRE[0][g] * (1.0f / 1024.0f);
    d->trim = (float)DR_TRIM[0][g] * (1.0f / 256.0f);
}

/* in: 24-bit samples (1.0 = 2^23), stride 'step'; out: Q15 (+-4.0 clamp, as dr_chain) */
static void rvd_run(rvd_t *d, const int32_t *in, uint32_t step, int32_t *out, uint32_t n)
{
    const float dcb = (float)DR_DCB * (1.0f / 32768.0f);
    float hx = d->hx, hy = d->hy, bx = d->bx, by = d->by, hc = d->hc, ig = d->ig, trim = d->trim;
    uint32_t i;
    for (i = 0; i < n; i++) {
        float xq = (float)in[i * step] * (1.0f / 2048.0f);   /* 24-bit -> Q12 units, no rounding */
        float g, w, o;
        hy = (hy + xq - hx) * hc;
        hx = xq;
        g = hy * ig;
        g = g > 32767.0f ? 32767.0f : g < -32768.0f ? -32768.0f : g;
        w = rvd_ws(g);
        by = w - bx + by * dcb;
        bx = w;
        o = by * trim;
        o = o > 131071.0f ? 131071.0f : o < -131072.0f ? -131072.0f : o;
        out[i] = (int32_t)(o >= 0.0f ? o + 0.5f : o - 0.5f);
    }
    d->hx = hx;
    d->hy = hy;
    d->bx = bx;
    d->by = by;
}

/* ---- equaliser: OrganVave's LOW (120 Hz) and HIGH (4 kHz) shelves, -12 .. +12 dB, direct form I in float ---- */
typedef struct {
    float c[2][5];                      /* low, high: b0 b1 b2 a1 a2 */
    float s[2][2][4];                   /* channel, band: x1 x2 y1 y2 */
    uint32_t on;                        /* bit 0 low, bit 1 high: the bands that are not flat */
} rve_t;

static void rve_clear(rve_t *e)
{
    uint32_t i;
    for (i = 0; i < sizeof e->s / sizeof(float); i++)
        ((float *)e->s)[i] = 0.0f;
}

/* low_db, high_db: -12 .. +12 */
static void rve_set(rve_t *e, int32_t low_db, int32_t high_db)
{
    uint32_t i;
    int32_t lo = low_db < -12 ? -12 : low_db > 12 ? 12 : low_db;
    int32_t hi = high_db < -12 ? -12 : high_db > 12 ? 12 : high_db;
    for (i = 0; i < 5u; i++) {
        e->c[0][i] = (float)EQ_LS[lo + 12][i] * (1.0f / 16384.0f);
        e->c[1][i] = (float)EQ_HS[hi + 12][i] * (1.0f / 16384.0f);
    }
    e->on = (lo ? 1u : 0u) | (hi ? 2u : 0u);
}

static void rve_init(rve_t *e)
{
    rve_clear(e);
    rve_set(e, 0, 0);
}

static inline float rve_bq(float *s, const float *c, float x)
{
    float y = c[0] * x + c[1] * s[0] + c[2] * s[1] - c[3] * s[2] - c[4] * s[3];
    s[1] = s[0];
    s[0] = x;
    s[3] = s[2];
    s[2] = y;
    return y;
}

/* in place, Q15 integers */
static void rve_block(rve_t *e, int32_t *l, int32_t *r, uint32_t n)
{
    uint32_t i, k;
    for (i = 0; i < n; i++) {
        float a = (float)l[i], b = (float)r[i];
        for (k = 0; k < 2u; k++) {
            if (!((e->on >> k) & 1u))
                continue;
            a = rve_bq(e->s[0][k], e->c[k], a);
            b = rve_bq(e->s[1][k], e->c[k], b);
        }
        a = a > 131071.0f ? 131071.0f : a < -131072.0f ? -131072.0f : a;
        b = b > 131071.0f ? 131071.0f : b < -131072.0f ? -131072.0f : b;
        l[i] = (int32_t)(a >= 0.0f ? a + 0.5f : a - 0.5f);
        r[i] = (int32_t)(b >= 0.0f ? b + 0.5f : b - 0.5f);
    }
}
#endif
