/* SPDX-License-Identifier: GPL-3.0-only
 * RotoVerse: overdrive + Leslie + reverb + equalizer for the M-VAVE Galaxia.
 *
 * Stage 2 so far: controls, bypass, overdrive, Leslie (slow, fast, stop), equalizer, LEDs and output level.
 * Not ported yet: reverb (K4).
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
#include "eng_eq.h"                       /* the equaliser, from OrganVave (GPL-3.0-only) */
#include "eng_drive.h"                    /* the overdrive, from OrganVave (GPL-3.0-only) */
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
static volatile uint32_t rv_preset;           /* 0..8, from K2 */

/* the overdrive (dr_t per channel, OrganVave's engine): K1 gain, 0.1 .. 10.0; 0 is the bypass. TUBE DRIVE, output 0 dB */
static dr_t rv_drl, rv_drr;
static volatile uint8_t rv_dr_on;
/* the equaliser (eq_t, OrganVave's engine): K5 bass (LOW shelf, 120 Hz), K6 treble (HIGH shelf, 4 kHz), -12..+12 dB */
static eq_t rv_eq;
static volatile uint8_t rv_eq_on;
#define RV_FRAMES_MAX 128u
static int32_t rv_el[RV_FRAMES_MAX], rv_er[RV_FRAMES_MAX];   /* the chain's working buffers, Q15 */
static int32_t rv_xl[RV_FRAMES_MAX], rv_xr[RV_FRAMES_MAX];   /* the drive's input, Q13 */
#define RV_DR_TYPE_TUBE 2u                                    /* the patch byte of TUBE DRIVE (eng_drive.h) */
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
 * (1.0 = 2^23): the chain takes them >> 10 into the drive (Q13) and >> 8 to bypass it (Q15), and returns them << 8. */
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
#ifdef RV_NO_DRIVE
    if (0) {
#else
    if (rv_dr_on) {
#endif
        for (i = 0; i < frames; i++) {
            rv_xl[i] = (in[2 * i] + 512) >> 10;                  /* rounded: a floor biases the noise to a DC */
            rv_xr[i] = ((mono ? in[2 * i] : in[2 * i + 1]) + 512) >> 10;
        }
        dr_run_ex(&rv_drl, rv_xl, rv_el, frames);
        dr_run_ex(&rv_drr, rv_xr, rv_er, frames);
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
                eq_clear(&rv_eq);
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
    for (i = 0; i < frames; i++) {
        rv_el[i] = rv_ol[i];
        rv_er[i] = rv_or[i];
    }
#ifndef RV_NO_EQ
    if (rv_eq_on)
        eq_block(&rv_eq, rv_el, rv_er, frames);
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
/* a knob at 0..1023 as -12..+12 dB around its centre (512 = 0 dB), in the equaliser's patch byte */
static uint32_t rv_knob_db_byte(uint32_t k)
{
    int32_t db = ((int32_t)k - 512) * 12 / 512;
    db = db < -12 ? -12 : db > 12 ? 12 : db;
    return eq_byte(db);
}

static void rv_read_knobs(void)
{
    uint32_t k3 = gx_in.knob[RV_K3];
    uint32_t low = rv_knob_db_byte(gx_in.knob[RV_K5]), high = rv_knob_db_byte(gx_in.knob[RV_K6]);
    /* K1: 0 is the drive's bypass; 1..100 is the gain in tenths (0.1 .. 10.0) */
    uint32_t gain = (uint32_t)gx_in.knob[RV_K1] * 100u / 1023u;
    if (gain > 100u)
        gain = 100u;
    rv_dr_on = gain > 0u;
    if (rv_dr_on) {
        dr_user(&rv_drl, RV_DR_TYPE_TUBE, gain, 4u);      /* output 4 = 0 dB */
        dr_user(&rv_drr, RV_DR_TYPE_TUBE, gain, 4u);
    }
    rv_preset = gx_selector_position(gx_in.knob[RV_K2], rv_preset);   /* 0..8, with hysteresis */
    /* K3: 0..1023 maps to 0..2 (Q10): 1024 = unity; full scale is +6 dB */
    rv_master = k3 >= 1020u ? 2048u : (k3 * 2048u) / 1023u;
    eq_set(&rv_eq, low, 0u, 0u, high);           /* mid band flat for now */
    rv_eq_on = low != 0u || high != 0u;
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
static void rv_leslie_apply(void)
{
    if (rv_applied == rv_leslie)
        return;
    rv_applied = rv_leslie;
    if (rv_leslie == LESLIE_FAST)
        rot_target(&rv_rot, rot_inc(6500u), rot_inc(5955u));
    else if (rv_leslie == LESLIE_SLOW)
        rot_target(&rv_rot, rot_inc(672u), rot_inc(600u));
    else
        rot_target(&rv_rot, 0u, 0u);
}

static void app_init(void)
{
    dr_init(&rv_drl);
    dr_init(&rv_drr);
    eq_init(&rv_eq);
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

static int app_command(const char *line, uint32_t n)
{
    (void)line; (void)n;
    return 0;
}

static void app_status(void)
{
    gx_putd("on=", rv_on);
    gx_putd("leslie=", rv_leslie);
    gx_putd("preset=", rv_preset);
    gx_putd("master_q10=", rv_master);
    gx_putd("eq_on=", rv_eq_on);
    gx_putd("drive_on=", rv_dr_on);
}
