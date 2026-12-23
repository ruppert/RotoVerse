/* SPDX-License-Identifier: GPL-3.0-only
 * Host test for app/rv_store.h on a simulated NOR: a save that loses power at every step (erase, each program byte, the commit
 * header) must leave either the old or the new payload, never garbage; a damaged newest copy falls back to the older one; the
 * store refuses any access outside 0xF4000..0xF5FFF. Build: gcc -std=gnu11 -O2 -Iapp -o store_host tests/store_host.c */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "rv_store.h"

#define NOR_SIZE 0x100000u
static uint8_t nor[NOR_SIZE];
static long budget = -1;                         /* power-loss injection: the ops left before the cut (-1: never) */
static int cut;                                  /* set once the power is lost: every later op fails */
static long ops;                                 /* ops run, for the sweep */

/* one program byte or one erase is one op; a cut stops the op where it is (a partial write stays) */
static int tick(void)
{
    if (cut)
        return 0;
    ops++;
    if (budget == 0) {
        cut = 1;
        return 0;
    }
    if (budget > 0)
        budget--;
    return 1;
}

static int rvs_read(uint32_t off, void *dst, uint32_t n)
{
    if (!rvs_inside(off, n) || off + n > NOR_SIZE)
        return -8;
    memcpy(dst, nor + off, n);
    return 0;
}
static int rvs_erase(uint32_t off)
{
    if (!rvs_inside(off, RVS_SECTOR) || off % RVS_SECTOR)
        return -8;
    if (!tick())
        return -1;
    memset(nor + off, 0xFF, RVS_SECTOR);
    return 0;
}
static int rvs_prog(uint32_t off, const void *src, uint32_t n)
{
    uint32_t i;
    const uint8_t *s = src;
    if (!rvs_inside(off, n))
        return -8;
    for (i = 0; i < n; i++) {
        if (!tick())
            return -1;
        nor[off + i] &= s[i];                    /* NOR: programming only clears bits */
    }
    return 0;
}

static uint8_t pay_a[300], pay_b[300], got[300];
static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s (line %d)\n", msg, __LINE__); fails++; } } while (0)

static void reset(void) { memset(nor, 0xFF, sizeof nor); cut = 0; budget = -1; ops = 0; }

int main(void)
{
    uint32_t k, n;
    long total;
    int rc;
    for (k = 0; k < sizeof pay_a; k++) { pay_a[k] = (uint8_t)(k * 7 + 1); pay_b[k] = (uint8_t)(k * 13 + 5); }

    /* 1. empty: nothing to load */
    reset();
    CHECK(rvs_load(got, sizeof got) < 0, "empty store loads nothing");

    /* 2. first save, then load it back */
    reset();
    CHECK(rvs_save(pay_a, 200) == 0, "first save");
    n = (uint32_t)rvs_load(got, sizeof got);
    CHECK(n == 200 && memcmp(got, pay_a, 200) == 0, "first save loads back");

    /* 3. a second save goes to the other copy and wins */
    CHECK(rvs_save(pay_b, 250) == 0, "second save");
    n = (uint32_t)rvs_load(got, sizeof got);
    CHECK(n == 250 && memcmp(got, pay_b, 250) == 0, "the newer save loads");

    /* 4. power lost at every op of a save: the old payload or the new one loads, never garbage, never nothing */
    reset();
    CHECK(rvs_save(pay_a, 200) == 0, "baseline save");
    total = ops;
    CHECK(rvs_save(pay_b, 250) == 0, "baseline second save");
    total = ops - total;                          /* ops of the second save, from a fresh baseline below */
    for (k = 0; k <= 800; k++) {
        uint32_t c;
        reset();
        CHECK(rvs_save(pay_a, 200) == 0, "sweep baseline");
        ops = 0;
        budget = (long)k;
        rc = rvs_save(pay_b, 250);
        cut = 0;
        budget = -1;
        n = (uint32_t)rvs_load(got, sizeof got);
        c = n == 250 && memcmp(got, pay_b, 250) == 0;
        if (rc == 0 && !c) { printf("FAIL: save reported ok but the new payload did not load (cut %lu)\n", (unsigned long)k); fails++; }
        if (!c && !(n == 200 && memcmp(got, pay_a, 200) == 0)) {
            printf("FAIL: after a cut at op %lu neither payload loads (n=%u)\n", (unsigned long)k, n);
            fails++;
            break;
        }
        if (k > ops + 2 && rc == 0 && budget == -1 && !c) { /* (informational) */ }
        if (rc == 0 && k >= ops) break;            /* the save finished before the cut: the sweep is done */
    }
    CHECK(total > 0, "a save has ops");

    /* 5. the newest copy damaged (a bit flipped in its payload): the older one loads */
    reset();
    CHECK(rvs_save(pay_a, 200) == 0, "damage: first");
    CHECK(rvs_save(pay_b, 250) == 0, "damage: second");
    {
        uint32_t i, hit = 0;
        for (i = 0; i < 2; i++) {
            uint32_t base = i ? RVS_B : RVS_A;
            rvs_hdr_t h; memcpy(&h, nor + base, RVS_HDR);
            if (h.seq == 2) { nor[base + RVS_PAY_OFF + 10] ^= 0x01; hit = 1; }
        }
        CHECK(hit, "damage: found the newest");
        n = (uint32_t)rvs_load(got, sizeof got);
        CHECK(n == 200 && memcmp(got, pay_a, 200) == 0, "a damaged newest copy falls back to the older one");
    }

    /* 6. the store refuses the flash outside its sectors */
    CHECK(rvs_read(0x4000u, got, 8) == -8, "read refused outside the store");
    CHECK(rvs_prog(0xF3FF0u, pay_a, 32) == -8, "program refused below the store");
    CHECK(rvs_prog(0xF5FF8u, pay_a, 16) == -8, "program refused past the store");
    CHECK(rvs_erase(0xF6000u) == -8, "erase refused past the store");

    if (fails)
        printf("store_host: FAILED (%d)\n", fails);
    else
        printf("store_host: all passed (%ld ops in a save)\n", total);
    return fails != 0;
}
