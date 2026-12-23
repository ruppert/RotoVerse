/* SPDX-License-Identifier: GPL-3.0-only
 * RotoVerse: overdrive + Leslie + reverb + equalizer for the M-VAVE Galaxia.
 *
 * Stage 2: controls, bypass, overdrive, Leslie (slow, fast, stop), reverb (K4 send), equalizer, LEDs and output level.
 * The overdrive and the equalizer run in float (rv_dsp.h): the integer originals made a digital noise on a pedal input.
 *
 * Knobs (names from the owner's mapping):
 *   K1 overdrive gain          K2 preset selector (9 positions)   K3 master output
 *   K4 reverb send             K5 bass                            K6 treble
 * Footswitches:
 *   ON/OFF  (left)   bypass the whole pedal; the input is copied to the output
 *   HOLD    (right)  tap: slow <-> fast; hold 2 s: Leslie stop; a tap from stop goes to slow
 * LEDs:
 *   red on   = effects on (ON)
 *   green on = Leslie fast; off = slow; 2 quick blinks and a 1 s pause = stop
 *
 * Built on GalaxiaSDK (MPL-2.0, Hugelton / David Hilowitz): see sdk/ and CREDITS.md. */
#define GX_USB_PRODUCT "Galaxia"
#include "gx_runtime.c"
#include "rv_dsp.h"                       /* the overdrive and the equaliser, OrganVave's in float (see the file) */
#include "rv_reverb.h"                    /* the reverb, OrganVave's ROOM in float (see the file) */

#include "rv_store.h"                    /* the presets' store on the flash (its own range, see the file) */

/* ---- the presets' flash store (rv_store.h): the runtime's flash functions, each call inside the store's range ---- */
static int rvs_read(uint32_t off, void *dst, uint32_t n)
{
    uint8_t *d = dst;
    while (n) {
        uint32_t k = n > 256u ? 256u : n, f = irq_save();
        int rc = FL_FAR(fl_read_ram)(off, d, k);
        irq_restore(f);
        if (rc)
            return rc;
        off += k;
        d += k;
        n -= k;
    }
    return 0;
}
static int rvs_erase(uint32_t off)              /* IRQs off for the erase (tens of ms): the audio stalls, once per save */
{
    uint32_t took = 0, f;
    int rc;
    if (!rvs_inside(off, RVS_SECTOR))
        return -8;
    f = irq_save();
    rc = FL_FAR(fl_erase4k_ram)(off, &took);
    irq_restore(f);
    return rc;
}
static int rvs_prog(uint32_t off, const void *src, uint32_t n)
{
    if (!rvs_inside(off, n))
        return -8;
    return fl_write(off, (const uint8_t *)src, n);
}
#define ROT_RAM                           /* the main displacement table in SRAM (rot_load_tables) */
#include "eng_rotary.h"                   /* the Leslie, from OrganVave (GPL-3.0-only) */

/* ---- control map ---- */
#define RV_K1 GX_KNOB_LEFT_TOP            /* overdrive gain */
#define RV_K2 GX_KNOB_SELECTOR            /* preset */
#define RV_K3 GX_KNOB_RIGHT_TOP           /* master out */
#define RV_K4 GX_KNOB_LEFT_BOTTOM         /* reverb send */
#define RV_K5 GX_KNOB_MIDDLE_BOTTOM       /* bass */
#define RV_K6 GX_KNOB_RIGHT_BOTTOM        /* treble */
#define RV_SW_ONOFF GX_SW_LEFT
#define RV_SW_HOLD  GX_SW_RIGHT

#define RV_HOLD_MS 2000u                  /* hold time for Leslie stop */
#define RV_BLINK_PERIOD_MS 1400u          /* stop pattern: 2 blinks, then 1 s pause */

enum { LESLIE_SLOW, LESLIE_FAST, LESLIE_STOP };

static volatile uint32_t rv_on = 1u;      /* ON/OFF: 1 = effects on */
static volatile uint32_t rv_leslie = LESLIE_SLOW;
static volatile uint32_t rv_master = 1024u;   /* Q10 gain from K3: 1024 = unity */
static volatile uint32_t rv_preset = 0xFFu;   /* 0..8, from K2 (0xFF until the first read) */

/* ---- presets: every setting of every effect, the knobs included (K1, K3 .. K6, in their 0..1023), and ON/OFF and the Leslie's
 * state. A preset change loads all of them; a knob changes its value only when it is moved: until the knob's position passes
 * the loaded value (pickup), the preset's value holds, so a change of preset does not jump the sound. The factory presets are
 * placeholders for the owner to edit (the editor and the flash storage come next). */
typedef struct {
    uint8_t on;                                   /* 1: effects on */
    uint8_t leslie;                               /* LESLIE_SLOW, LESLIE_FAST or LESLIE_STOP */
    uint16_t k[5];                                /* K1 overdrive gain, K3 master, K4 reverb send, K5 bass, K6 treble (slot order) */
    uint8_t rsize, rtone;                         /* the reverb's SIZE and TONE, 0 .. 127 */
    uint16_t horn_slow, horn_fast, drum_slow, drum_fast;   /* the Leslie's speeds, milli-hertz */
} rv_preset_t;
enum { RV_SLOT_K1, RV_SLOT_K3, RV_SLOT_K4, RV_SLOT_K5, RV_SLOT_K6, RV_SLOTS };
static const uint8_t RV_SLOT_GX[RV_SLOTS] = {RV_K1, RV_K3, RV_K4, RV_K5, RV_K6};
#define RV_PICKUP 12u                             /* a knob within this of a loaded value takes over again */
#define RV_NPRESET 9u
static const rv_preset_t rv_factory[RV_NPRESET] = {
    /* on  leslie        K1   K3   K4   K5   K6   size tone   horn  horn  drum  drum */
    {1, LESLIE_SLOW, {   0, 700, 300, 512, 512}, 90, 67, 672, 6500, 600, 5955},
    {1, LESLIE_FAST, { 300, 700, 400, 512, 600}, 90, 67, 672, 6500, 600, 5955},
    {1, LESLIE_SLOW, { 600, 700, 200, 600, 512}, 60, 40, 672, 6500, 600, 5955},
    {1, LESLIE_FAST, {   0, 700, 600, 512, 512}, 120, 80, 672, 6500, 600, 5955},
    {1, LESLIE_STOP, { 500, 700, 200, 512, 400}, 80, 60, 672, 6500, 600, 5955},
    {1, LESLIE_SLOW, { 900, 600, 100, 700, 700}, 70, 50, 672, 6500, 600, 5955},
    {1, LESLIE_FAST, { 200, 800, 500, 400, 600}, 100, 90, 672, 6500, 600, 5955},
    {0, LESLIE_SLOW, { 512, 700, 350, 512, 512}, 90, 67, 672, 6500, 600, 5955},
    {1, LESLIE_SLOW, { 400, 700, 350, 512, 512}, 127, 127, 672, 6500, 600, 5955},
};
static rv_preset_t rv_pr[RV_NPRESET];        /* the presets in RAM */
static uint8_t rv_rsize, rv_rtone;           /* the reverb's SIZE and TONE in use */
/* the bank as bytes: a version, then per preset 22 bytes (on, leslie, five knobs as 16-bit, size, tone, four speeds as 16-bit) */
#define RV_BANK_VER 1u
#define RV_PRE_BYTES 22u
#define RV_BANK_LEN (1u + RV_NPRESET * RV_PRE_BYTES)
static uint8_t rv_bank[RV_BANK_LEN];
static uint16_t rv_spd[4];                    /* the current preset's Leslie speeds: horn slow, horn fast, drum slow, drum fast */
static uint32_t rv_kv[RV_SLOTS];              /* the knobs' values in use, 0..1023 */
static uint8_t rv_kpick[RV_SLOTS];            /* 1: a loaded value holds until its knob passes it */

/* the overdrive (rvd_t per channel: OrganVave's TUBE DRIVE in float): K1 gain, 0.1 .. 10.0; 0 is the bypass */
static rvd_t rv_drl, rv_drr;
/* the equaliser (rve_t: OrganVave's shelves in float): K5 bass (120 Hz), K6 treble (4 kHz), -12..+12 dB */
static rve_t rv_eq;
/* the reverb (rvr_t: OrganVave's ROOM in float): K4 is its send, 0 .. 1023 */
static rvr_t rv_rvb;
/* the knobs' settings, written by app_poll and taken by app_audio at the start of a block (so a block never runs on
 * half-written coefficients) */
static volatile uint32_t rv_gain_req;          /* 0..100 */
static volatile int32_t rv_lo_req, rv_hi_req;  /* -12..+12 dB */
static volatile uint32_t rv_send_req;          /* K4, 0..1023 */
static uint32_t rv_send_cur = 0xFFFFFFFFu;
static uint32_t rv_gain_cur;
static int32_t rv_lo_cur, rv_hi_cur;
#define RV_FRAMES_MAX 128u
static int32_t rv_el[RV_FRAMES_MAX], rv_er[RV_FRAMES_MAX];   /* the chain's working buffers, Q15 */
/* the Leslie (rot_t, OrganVave's engine): a mono sum in, stereo out. Always on; HOLD sets its speed (see rv_leslie_apply) */
static rot_t rv_rot;
static int32_t rv_mono[RV_FRAMES_MAX], rv_ol[RV_FRAMES_MAX], rv_or[RV_FRAMES_MAX];
#define RV_ROT_CTL 32u                                        /* the Leslie's block: rot_block takes at most this many */
/* the speeds in milli-hertz, from setBfree (horn 0.672 / 6.5 Hz, drum 0.600 / 5.955 Hz), as OrganVave's slow and fast */
static uint32_t rv_applied = 99u;
/* the quiet input (a peak under 8 of 32768) for 1500 blocks of 32 samples (1.1 s) empties the cabinet and the equaliser */
#define RV_QUIET_PEAK 8
#define RV_IDLE_SAMPLES (1500u * 32u)
static uint32_t rv_quiet;
static int32_t rv_dcx, rv_dcy, rv_dce;      /* the Leslie input's DC blocker: the last input and output, and the rounding remainder */

/* ---- audio: the bypass, then the chain: overdrive, equaliser, master ----
 * OrganVave's engines work in Q15 (1.0 = 32768) and the drive takes Q13 in; the Galaxia's samples are 24-bit in an int32
 * (1.0 = 2^23): the drive takes them as they are (float, rv_dsp.h); without it they go >> 8 (Q15); the chain returns
 * them << 8. */
static void app_audio(const int32_t *in, int32_t *out, uint32_t frames)
{
    uint32_t i, g = rv_master, mono = gx_mono_input();
    if (!rv_on || frames > RV_FRAMES_MAX) {    /* bypass: the input goes straight out */
        for (i = 0; i < frames; i++) {
            int32_t l = in[2 * i], r = mono ? l : in[2 * i + 1];
            out[2 * i] = l;
            out[2 * i + 1] = r;
        }
        return;
    }
    {                                          /* the knobs' settings, taken once a block */
        uint32_t gq = rv_gain_req;
        int32_t lq = rv_lo_req, hq = rv_hi_req;
        if (gq != rv_gain_cur) {
            rv_gain_cur = gq;
            if (gq) {
                rvd_gain(&rv_drl, gq);
                rvd_gain(&rv_drr, gq);
            }
        }
        if (rv_send_req != rv_send_cur) {
            rv_send_cur = rv_send_req;
            rvr_send(&rv_rvb, (float)rv_send_cur * (1.0f / 1023.0f));
        }
        if (lq != rv_lo_cur || hq != rv_hi_cur) {
            rv_lo_cur = lq;
            rv_hi_cur = hq;
            rve_set(&rv_eq, lq, hq);
        }
    }
#ifdef RV_NO_DRIVE
    if (0) {
#else
    if (rv_gain_cur) {
#endif
        rvd_run(&rv_drl, in, 2u, rv_el, frames);                 /* the 24-bit input as it is: no rounding */
        rvd_run(&rv_drr, mono ? in : in + 1, 2u, rv_er, frames);
    } else {
        for (i = 0; i < frames; i++) {
            rv_el[i] = (in[2 * i] + 128) >> 8;
            rv_er[i] = ((mono ? in[2 * i] : in[2 * i + 1]) + 128) >> 8;
        }
    }
    /* the Leslie: the mono sum (clamped to +-1.0, Q15) in, the stereo cabinet out (Q15), in blocks of RV_ROT_CTL.
     * Quiet input for about 1.1 s empties the cabinet and the equaliser (OrganVave's ROT_IDLE_BLOCKS): the rounding of a
     * recursive filter this low leaves a faint tone running after the sound, which is the constant background noise */
    {
        int32_t pk = 0;
        for (i = 0; i < frames; i++) {
            int32_t m = (rv_el[i] + rv_er[i]) >> 1;
            m = m > 32767 ? 32767 : m < -32768 ? -32768 : m;
            /* a DC blocker (10 Hz, the drive's): the converter's offset, put through the turning horn, is heard at the rotor's
             * speed as a tone, so it goes before the Leslie */
            m = dr_dcb(m, rv_dcx, rv_dcy, 32768 - DR_DCB, &rv_dce);
            rv_dcx = (rv_el[i] + rv_er[i]) >> 1;
            rv_dcx = rv_dcx > 32767 ? 32767 : rv_dcx < -32768 ? -32768 : rv_dcx;
            rv_dcy = m;
            rv_mono[i] = m > 32767 ? 32767 : m < -32768 ? -32768 : m;
            if (rv_mono[i] > pk)
                pk = rv_mono[i];
            else if (-rv_mono[i] > pk)
                pk = -rv_mono[i];
        }
        if (pk >= RV_QUIET_PEAK) {
            rv_quiet = 0u;
        } else if (rv_quiet < RV_IDLE_SAMPLES) {
            rv_quiet += frames;
            if (rv_quiet >= RV_IDLE_SAMPLES) {
                rot_flush(&rv_rot);
                rve_clear(&rv_eq);
            }
        }
    }
#ifndef RV_NO_LESLIE
    for (i = 0; i < frames; i += RV_ROT_CTL) {
        uint32_t n = frames - i < RV_ROT_CTL ? frames - i : RV_ROT_CTL;
        rot_block(&rv_rot, rv_mono + i, rv_ol + i, rv_or + i, n);
    }
#else
    for (i = 0; i < frames; i++) { rv_ol[i] = rv_mono[i]; rv_or[i] = rv_mono[i]; }   /* test build: the Leslie off */
#endif
    /* the reverb: its input is the mono sum of the Leslie's outputs; its wet left and right are added to the dry, as OrganVave's
     * mix does (the send is the input's gain) */
#ifndef RV_NO_REVERB
    for (i = 0; i < frames; i++) {
        float wl, wr;
        int32_t l, r;
        rvr_sample(&rv_rvb, (float)(rv_ol[i] + rv_or[i]) * 0.5f, &wl, &wr);
        l = rv_ol[i] + (int32_t)(wl >= 0.0f ? wl + 0.5f : wl - 0.5f);
        r = rv_or[i] + (int32_t)(wr >= 0.0f ? wr + 0.5f : wr - 0.5f);
        rv_el[i] = l > 131071 ? 131071 : l < -131072 ? -131072 : l;
        rv_er[i] = r > 131071 ? 131071 : r < -131072 ? -131072 : r;
    }
#else
    for (i = 0; i < frames; i++) {
        rv_el[i] = rv_ol[i];
        rv_er[i] = rv_or[i];
    }
#endif
#ifndef RV_NO_EQ
    if (rv_eq.on)
        rve_block(&rv_eq, rv_el, rv_er, frames);
#endif
    for (i = 0; i < frames; i++) {
        int32_t l = rv_el[i] * 256, r = rv_er[i] * 256;      /* back to 24 bits */
        l = l > 8388607 ? 8388607 : l < -8388608 ? -8388608 : l;
        r = r > 8388607 ? 8388607 : r < -8388608 ? -8388608 : r;
        out[2 * i] = (int32_t)(((int64_t)l * g) >> 10);
        out[2 * i + 1] = (int32_t)(((int64_t)r * g) >> 10);
    }
}

/* ---- controls ---- */
/* a knob with a dead band: the reading moves only when the knob moves by more than RV_KNOB_HYST (the ADC's jitter would
 * otherwise flip a setting back and forth at a step's edge) */
#define RV_KNOB_HYST 4u
static uint32_t rv_knob(uint32_t idx)
{
    static uint32_t held[GX_KNOBS], init;
    uint32_t k = gx_in.knob[idx];
    if (!(init & (1u << idx)) || k > held[idx] + RV_KNOB_HYST || k + RV_KNOB_HYST < held[idx]
        || (k == 0u) || (k >= 1023u)) {
        held[idx] = k;
        init |= 1u << idx;
    }
    return held[idx];
}

/* a knob at 0..1023 as -12..+12 dB around its centre (512 = 0 dB) */
static int32_t rv_knob_db(uint32_t k)
{
    int32_t db = ((int32_t)k - 512) * 12 / 511;
    return db < -12 ? -12 : db > 12 ? 12 : db;
}

static void rv_put16(uint8_t *b, uint32_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }
static uint32_t rv_get16(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8; }

static void rv_pack(uint8_t *b)
{
    uint32_t p, s;
    b[0] = RV_BANK_VER;
    for (p = 0; p < RV_NPRESET; p++) {
        const rv_preset_t *q = &rv_pr[p];
        uint8_t *d = b + 1u + p * RV_PRE_BYTES;
        d[0] = q->on;
        d[1] = q->leslie;
        for (s = 0; s < 5u; s++)
            rv_put16(d + 2u + 2u * s, q->k[s]);
        d[12] = q->rsize;
        d[13] = q->rtone;
        rv_put16(d + 14, q->horn_slow);
        rv_put16(d + 16, q->horn_fast);
        rv_put16(d + 18, q->drum_slow);
        rv_put16(d + 20, q->drum_fast);
    }
}

/* the bank as stored: 0 when it is a bank of this version with values in range (anything else keeps the factory presets) */
static int rv_unpack(const uint8_t *b, uint32_t n)
{
    uint32_t p, s;
    if (n != RV_BANK_LEN || b[0] != RV_BANK_VER)
        return -1;
    for (p = 0; p < RV_NPRESET; p++) {
        const uint8_t *d = b + 1u + p * RV_PRE_BYTES;
        rv_preset_t *q = &rv_pr[p];
        if (d[0] > 1u || d[1] > LESLIE_STOP)
            return -1;
        q->on = d[0];
        q->leslie = d[1];
        for (s = 0; s < 5u; s++) {
            if (rv_get16(d + 2u + 2u * s) > 1023u)
                return -1;
            q->k[s] = (uint16_t)rv_get16(d + 2u + 2u * s);
        }
        if (d[12] > 127u || d[13] > 127u)
            return -1;
        q->rsize = d[12];
        q->rtone = d[13];
        q->horn_slow = (uint16_t)rv_get16(d + 14);
        q->horn_fast = (uint16_t)rv_get16(d + 16);
        q->drum_slow = (uint16_t)rv_get16(d + 18);
        q->drum_fast = (uint16_t)rv_get16(d + 20);
        if (q->horn_slow < 1u || q->horn_fast < 1u || q->drum_slow < 1u || q->drum_fast < 1u ||
            q->horn_slow > 10000u || q->horn_fast > 10000u || q->drum_slow > 10000u || q->drum_fast > 10000u)
            return -1;
    }
    return 0;
}

/* a knob's value in use: it follows the knob, except that a value loaded by a preset holds until the knob passes it */
static uint32_t rv_slot(uint32_t s)
{
    uint32_t raw = rv_knob(RV_SLOT_GX[s]);
    uint32_t d = raw > rv_kv[s] ? raw - rv_kv[s] : rv_kv[s] - raw;
    if (rv_kpick[s]) {
        if (d <= RV_PICKUP)
            rv_kpick[s] = 0u;
        return rv_kv[s];
    }
    rv_kv[s] = raw;
    return raw;
}

/* the live settings are the current preset's (in RAM: a change of preset keeps them, the flash takes them on "presave") */
static void rv_capture(uint32_t p)
{
    rv_preset_t *q = &rv_pr[p];
    uint32_t s;
    q->on = (uint8_t)(rv_on ? 1u : 0u);
    q->leslie = (uint8_t)rv_leslie;
    for (s = 0; s < RV_SLOTS; s++)
        q->k[s] = (uint16_t)rv_kv[s];
    q->rsize = rv_rsize;
    q->rtone = rv_rtone;
    q->horn_slow = rv_spd[0];
    q->horn_fast = rv_spd[1];
    q->drum_slow = rv_spd[2];
    q->drum_fast = rv_spd[3];
}

/* a preset is loaded: all its settings; every knob holds its value until it is moved past it */
static void rv_load(uint32_t p)
{
    const rv_preset_t *q = &rv_pr[p];
    uint32_t s;
    rv_preset = p;
    rv_on = q->on;
    rv_leslie = q->leslie;
    for (s = 0; s < RV_SLOTS; s++) {
        rv_kv[s] = q->k[s];
        rv_kpick[s] = 1u;
    }
    rv_spd[0] = q->horn_slow;
    rv_spd[1] = q->horn_fast;
    rv_spd[2] = q->drum_slow;
    rv_spd[3] = q->drum_fast;
    rv_rsize = q->rsize;
    rv_rtone = q->rtone;
    rvr_params(&rv_rvb, q->rsize, q->rtone);
    rv_applied = 99u;
}

static void rv_read_knobs(void)
{
    uint32_t k1 = rv_slot(RV_SLOT_K1), k3 = rv_slot(RV_SLOT_K3), k4 = rv_slot(RV_SLOT_K4);
    uint32_t k5 = rv_slot(RV_SLOT_K5), k6 = rv_slot(RV_SLOT_K6);
    uint32_t p = gx_selector_position(gx_in.knob[RV_K2], rv_preset == 0xFFu ? 0u : rv_preset);   /* 0..8, with hysteresis */
    /* K1: 0 is the drive's bypass; 1..100 is the gain in tenths (0.1 .. 10.0) */
    uint32_t gain = k1 * 100u / 1023u;
    rv_gain_req = gain > 100u ? 100u : gain;
    rv_send_req = k4;
    rv_lo_req = rv_knob_db(k5);
    rv_hi_req = rv_knob_db(k6);
    /* K3: 0..1023 maps to 0..2 (Q10): 1024 = unity; full scale is +6 dB */
    rv_master = k3 >= 1020u ? 2048u : (k3 * 2048u) / 1023u;
    if (rv_preset == 0xFFu)
        rv_load(p);                               /* the first read: the K2 position's preset */
    else if (p != rv_preset) {
        rv_capture(rv_preset);                    /* the edits of the preset being left are kept in RAM */
        rv_load(p);                               /* the K2 position: its preset's settings */
    }
}

static void rv_leds(uint32_t now_ms)
{
    int green;
    if (!rv_on) {
        gx_led(0, 0);                          /* bypass: both off */
        return;
    }
    if (rv_leslie == LESLIE_FAST) green = 1;
    else if (rv_leslie == LESLIE_SLOW) green = 0;
    else {
        /* stop: 2 quick blinks (120 ms on / 120 ms off) then a 1 s pause */
        uint32_t t = now_ms % RV_BLINK_PERIOD_MS;
        green = (t < 120u) || (t >= 240u && t < 360u);
    }
    gx_led(1, green);
}

/* the Leslie's targets for the state: slow and fast set the horn and drum speeds, stop sets both to zero (the rotors ramp
 * down, as setBfree's ramp does). Called from app_poll: only when the state changes */
/* the stop: both rotors brake with a 0.45 s constant (the ramp is exponential, and it ends at a dead zone of 81 phase units:
 * from the fast speed the horn halts in about 4 s, from slow in about 3 s). Fast and slow keep the rotors' own constants
 * (horn 3.0 s, drum 1.371 s, from setBfree) for changes between them */
#define RV_STOP_US 450000u
static void rv_leslie_apply(void)
{
    if (rv_applied == rv_leslie)
        return;
    rv_applied = rv_leslie;
    if (rv_leslie == LESLIE_FAST) {
        rv_rot.k_hd = rot_k(3000000u);
        rv_rot.k_dd = rot_k(1371000u);
        rot_target(&rv_rot, rot_inc(rv_spd[1]), rot_inc(rv_spd[3]));
    } else if (rv_leslie == LESLIE_SLOW) {
        rv_rot.k_hd = rot_k(3000000u);
        rv_rot.k_dd = rot_k(1371000u);
        rot_target(&rv_rot, rot_inc(rv_spd[0]), rot_inc(rv_spd[2]));
    } else {
        rv_rot.k_hd = rot_k(RV_STOP_US);
        rv_rot.k_dd = rot_k(RV_STOP_US);
        rot_target(&rv_rot, 0u, 0u);
    }
}

static void app_init(void)
{
    rvd_init(&rv_drl);
    rvd_init(&rv_drr);
    rve_init(&rv_eq);
    rvr_init(&rv_rvb);
    {
        uint32_t p;
        for (p = 0; p < RV_NPRESET; p++)
            rv_pr[p] = rv_factory[p];
        {                                        /* the saved bank, if the flash has a valid one */
            int n = rvs_load(rv_bank, RV_BANK_LEN);
            if (n == (int)RV_BANK_LEN && rv_unpack(rv_bank, RV_BANK_LEN) != 0)
                for (p = 0; p < RV_NPRESET; p++)
                    rv_pr[p] = rv_factory[p];
        }
    }
    rv_send_cur = 0xFFFFFFFFu;
    rv_gain_cur = 0u;
    rv_lo_cur = rv_hi_cur = 0;
    rot_init(&rv_rot);
    rot_load_tables();
    rot_mic(&rv_rot, 180u);                 /* the mics face the horn's two sides (OrganVave's default) */
    rot_mic_dist(&rv_rot, 0u);              /* NORMAL distance */
    rv_applied = 99u;
    rv_read_knobs();
    rv_leslie_apply();
    rv_leds(0);
}

static void app_poll(uint32_t now_ms)
{
    static uint32_t prev_sw, hold_t;
    static uint32_t hold_down, hold_stopped;
    uint32_t sw = gx_in.switches;
    uint32_t pressed = sw & ~prev_sw;          /* rising edges: footswitch went down */
    uint32_t released = prev_sw & ~sw;

    rv_read_knobs();

    if (pressed & RV_SW_ONOFF) rv_on ^= 1u;   /* ON/OFF toggles bypass */

    if (pressed & RV_SW_HOLD) {                /* HOLD: remember when it went down */
        hold_down = 1u;
        hold_t = now_ms;
        hold_stopped = 0u;
    }
    if (hold_down && !hold_stopped && (sw & RV_SW_HOLD) && now_ms - hold_t >= RV_HOLD_MS) {
        rv_leslie = LESLIE_STOP;               /* held 2 s: stop */
        hold_stopped = 1u;
    }
    if (released & RV_SW_HOLD) {
        hold_down = 0u;
        if (!hold_stopped) {                   /* a tap, not a hold */
            if (rv_leslie == LESLIE_STOP) rv_leslie = LESLIE_SLOW;   /* tap from stop: slow */
            else rv_leslie = rv_leslie == LESLIE_FAST ? LESLIE_SLOW : LESLIE_FAST;
        }
    }
    prev_sw = sw;

    rv_leslie_apply();
    rv_leds(now_ms);
}

/* the console: "presave" writes the presets to the flash (about 40 ms with the audio stalled: an explicit save only) */
static int app_command(const char *line, uint32_t n)
{
    if (n == 7u && line[0] == 'p' && line[1] == 'r' && line[2] == 'e' && line[3] == 's' && line[4] == 'a' && line[5] == 'v' && line[6] == 'e') {
        int rc;
        rv_capture(rv_preset);
        rv_pack(rv_bank);
        rc = rvs_save(rv_bank, RV_BANK_LEN);
        gx_putd("presave=", (uint32_t)(rc < 0 ? -rc : 0));
        return 1;
    }
    return 0;
}

static void app_status(void)
{
    gx_putd("on=", rv_on);
    gx_putd("leslie=", rv_leslie);
    gx_putd("preset=", rv_preset);
    gx_putd("master_q10=", rv_master);
    gx_putd("eq_low_db=", (uint32_t)(rv_lo_cur + 12));
    gx_putd("eq_high_db=", (uint32_t)(rv_hi_cur + 12));
    gx_putd("drive_gain=", rv_gain_cur);
    gx_putd("reverb_send=", rv_send_cur);
}
