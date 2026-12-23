/* SPDX-License-Identifier: GPL-3.0-only
 * RotoVerse: the reverb, OrganVave's ROOM (fx.c, rev_room) in float.
 *
 * The same form as OrganVave's ROOM, which is Freeverb's: a send into four damped combs and two allpasses a side; the right
 * side's lengths are the left's +23 samples (Freeverb's stereo spread), so the two sides decorrelate. The wet signal is the
 * left side's output for the left and the right side's for the right (OrganVave's (a + b) / 2 and (a - b) / 2 added to the
 * mix, which is the same thing). The send is the input's gain; the feedback and the damping are OrganVave's for its SIZE and
 * TONE defaults (90 and 67 of 127: the feedback below), until the presets set them.
 *
 * Float, not OrganVave's integers: the integer combs round their feedback, and a recursive filter that rounds like that
 * leaves a faint tone running after the sound (the chorus of the overdrive's noise, see rv_dsp.h). Here the states decay
 * to zero and a sample that rounds to zero at the output is silence. The denormal range is flushed so the tail stops. */
#ifndef RV_REVERB_H
#define RV_REVERB_H

#define RVR_NCOMB 4u
#define RVR_NAP 2u
static const uint16_t RVR_COMB_L[RVR_NCOMB] = {1116, 1188, 1277, 1356};
static const uint16_t RVR_COMB_R[RVR_NCOMB] = {1139, 1211, 1300, 1379};   /* +23 samples: the stereo spread */
static const uint16_t RVR_AP_L[RVR_NAP] = {556, 441};
static const uint16_t RVR_AP_R[RVR_NAP] = {579, 464};
#define RVR_SUM_CL (1116u + 1188u + 1277u + 1356u)
#define RVR_SUM_CR (1139u + 1211u + 1300u + 1379u)
#define RVR_SUM_AL (556u + 441u)
#define RVR_SUM_AR (579u + 464u)

#define RVR_IN (2580.0f / 32768.0f)            /* the input's gain at full send: OrganVave's ROOM input (2580, Q15) */

typedef struct {
    float cl[RVR_SUM_CL], cr[RVR_SUM_CR];      /* the combs' delay lines (a left and a right line of each) */
    float al[RVR_SUM_AL], ar[RVR_SUM_AR];      /* the allpasses' */
    float lpl[RVR_NCOMB], lpr[RVR_NCOMB];      /* the combs' damping one-poles */
    uint16_t il[RVR_NCOMB], ir[RVR_NCOMB];     /* the combs' write indices */
    uint16_t ial[RVR_NAP], iar[RVR_NAP];       /* the allpasses' */
    float in;                                  /* the input gain (send x RVR_IN) */
    float feed, damp;                          /* the combs' feedback and the damping coefficient (from SIZE and TONE) */
} rvr_t;

/* a denormal (or any value under 1e-20) stops at zero: the tail's end is exact silence, not an endless tiny decay */
static inline float rvr_fl(float x)
{
    return (x < 1e-20f && x > -1e-20f) ? 0.0f : x;
}

static void rvr_clear(rvr_t *r)
{
    uint32_t i;
    for (i = 0; i < RVR_SUM_CL; i++) r->cl[i] = 0.0f;
    for (i = 0; i < RVR_SUM_CR; i++) r->cr[i] = 0.0f;
    for (i = 0; i < RVR_SUM_AL; i++) r->al[i] = 0.0f;
    for (i = 0; i < RVR_SUM_AR; i++) r->ar[i] = 0.0f;
    for (i = 0; i < RVR_NCOMB; i++) {
        r->lpl[i] = r->lpr[i] = 0.0f;
        r->il[i] = r->ir[i] = 0u;
    }
    for (i = 0; i < RVR_NAP; i++)
        r->ial[i] = r->iar[i] = 0u;
}

/* SIZE and TONE, 0 .. 127, as OrganVave's fx.c: the feedback (25000 + SIZE * 50) / 32768, the damping (127 - TONE) * 200 / 32768 */
static void rvr_params(rvr_t *r, uint32_t size, uint32_t tone)
{
    size = size > 127u ? 127u : size;
    tone = tone > 127u ? 127u : tone;
    r->feed = (25000.0f + (float)size * 50.0f) / 32768.0f;
    r->damp = (127.0f - (float)tone) * 200.0f / 32768.0f;
}

static void rvr_init(rvr_t *r)
{
    rvr_clear(r);
    r->in = RVR_IN;
    rvr_params(r, 90u, 67u);
}

/* the send, 0 .. 1 */
static inline void rvr_send(rvr_t *r, float send)
{
    r->in = send * RVR_IN;
}

/* one sample: x is the mono input (Q15 units, the sum of the Leslie's two outputs over 2); the wet left and right come out in
 * Q15 units. Freeverb's ROOM: each comb reads its delay, feeds it back through the damping one-pole, and writes the input
 * plus the feedback; the allpasses then diffuse the sum of the combs */
static inline void rvr_sample(rvr_t *r, float x, float *wl, float *wr)
{
    const float in = x * r->in;
    const float fb = r->feed, dp = r->damp;
    float a = 0.0f, b = 0.0f, *cl = r->cl, *cr = r->cr, *al = r->al, *ar = r->ar;
    uint32_t k;
    for (k = 0; k < RVR_NCOMB; k++) {
        float o = cl[r->il[k]], q = cr[r->ir[k]];
        float ll = o + dp * (r->lpl[k] - o), lr = q + dp * (r->lpr[k] - q);
        r->lpl[k] = rvr_fl(ll);
        r->lpr[k] = rvr_fl(lr);
        cl[r->il[k]] = in + fb * r->lpl[k];
        cr[r->ir[k]] = in + fb * r->lpr[k];
        if (++r->il[k] >= RVR_COMB_L[k]) r->il[k] = 0u;
        if (++r->ir[k] >= RVR_COMB_R[k]) r->ir[k] = 0u;
        cl += RVR_COMB_L[k];
        cr += RVR_COMB_R[k];
        a += o;
        b += q;
    }
    for (k = 0; k < RVR_NAP; k++) {
        float o = al[r->ial[k]], q = ar[r->iar[k]];
        al[r->ial[k]] = a + 0.5f * o;
        a = o - a;
        ar[r->iar[k]] = b + 0.5f * q;
        b = q - b;
        if (++r->ial[k] >= RVR_AP_L[k]) r->ial[k] = 0u;
        if (++r->iar[k] >= RVR_AP_R[k]) r->iar[k] = 0u;
        al += RVR_AP_L[k];
        ar += RVR_AP_R[k];
    }
    *wl = a;
    *wr = b;
}
#endif
