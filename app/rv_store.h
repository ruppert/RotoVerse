/* SPDX-License-Identifier: GPL-3.0-only
 * RotoVerse: the presets' store on the flash, in two 4 KiB sectors (A and B) at 0xF4000 and 0xF5000.
 *
 * The model is OrganVave's (storage.c): a save goes to the copy that is not the current one: erase the sector, program the
 * payload from offset 256, then the 32-byte header at offset 0 LAST. The header is the commit record (magic, sequence, length,
 * the payload's CRC, the header's CRC): a write cut off at any point leaves the previous copy in charge, and the load takes the
 * valid copy with the newest sequence. Every save is read back before it is reported as saved.
 *
 * The area is outside what the rest of the firmware uses on a Galaxia: the update staging is 0xE0000..0xE4FFF, the runtime's
 * saved settings 0xF0000..0xF1FFF, the key area 0xFF000 (docs/HARDWARE.md). The store checks RVS_LO..RVS_HI itself before any
 * access. The hooks rvs_read, rvs_erase and rvs_prog are the firmware's (main.c) or the host test's: they must take the same
 * arguments and return 0 on success.
 *
 * The caller packs the payload (the presets, in main.c) and gets it back the same way. */
#ifndef RV_STORE_H
#define RV_STORE_H

#define RVS_MAGIC 0x52565031u                  /* "RVP1" */
#define RVS_SECTOR 4096u
#define RVS_PAY_OFF 256u
#define RVS_PAY_MAX (RVS_SECTOR - RVS_PAY_OFF)
#define RVS_A 0xF4000u
#define RVS_B 0xF5000u
#define RVS_LO 0xF4000u                        /* the only range the store may touch */
#define RVS_HI 0xF6000u
#define RVS_HDR 32u

typedef struct {
    uint32_t magic;
    uint16_t slot, rsv16;                      /* the copy (0 A, 1 B) */
    uint32_t seq, len, crc, rsv[2];
    uint32_t hcrc;
} rvs_hdr_t;
_Static_assert(sizeof(rvs_hdr_t) == RVS_HDR, "rv_store header layout");

/* the hooks: defined by the firmware (main.c) or the host test, static, with these signatures */
static int rvs_read(uint32_t off, void *dst, uint32_t n);
static int rvs_erase(uint32_t off);
static int rvs_prog(uint32_t off, const void *src, uint32_t n);

/* the store's flash accesses, checked against its own range */
static int rvs_inside(uint32_t off, uint32_t n)
{
    return off >= RVS_LO && n <= RVS_HI - RVS_LO && off - RVS_LO <= RVS_HI - RVS_LO - n;
}

static uint32_t rvs_crc_add(uint32_t c, const uint8_t *b, uint32_t n)   /* CRC-32 (zlib), bitwise: a few hundred bytes at most */
{
    uint32_t i, k;
    for (i = 0; i < n; i++) {
        c ^= b[i];
        for (k = 0; k < 8u; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c;
}
static uint32_t rvs_crc(const uint8_t *b, uint32_t n) { return ~rvs_crc_add(0xFFFFFFFFu, b, n); }

static uint32_t rvs_sector(uint32_t copy) { return copy ? RVS_B : RVS_A; }

/* the commit record of a copy: 0 when it is valid */
static int rvs_head(uint32_t copy, rvs_hdr_t *h)
{
    uint8_t raw[RVS_HDR];
    uint32_t i;
    if (rvs_inside(rvs_sector(copy), RVS_HDR) == 0 || rvs_read(rvs_sector(copy), raw, RVS_HDR))
        return -1;
    for (i = 0; i < RVS_HDR; i++)
        ((uint8_t *)h)[i] = raw[i];
    if (h->magic != RVS_MAGIC || h->slot != copy || h->len == 0u || h->len > RVS_PAY_MAX)
        return -1;
    if (h->hcrc != rvs_crc(raw, RVS_HDR - 4u))
        return -1;
    return 0;
}

/* the payload of a valid copy, read into buf: 0 when its CRC matches */
static int rvs_body(uint32_t copy, const rvs_hdr_t *h, uint8_t *buf)
{
    if (!rvs_inside(rvs_sector(copy) + RVS_PAY_OFF, h->len) || rvs_read(rvs_sector(copy) + RVS_PAY_OFF, buf, h->len))
        return -1;
    return rvs_crc(buf, h->len) == h->crc ? 0 : -1;
}

/* the current copy: the newest valid one, or the other if the newest's payload fails its CRC. Returns the length in dst, -1 when
 * neither copy can be read or dst is too small */
static int rvs_load(uint8_t *dst, uint32_t max)
{
    rvs_hdr_t h[2];
    int v[2], i;
    uint32_t first = 0u;
    v[0] = rvs_head(0u, &h[0]) == 0;
    v[1] = rvs_head(1u, &h[1]) == 0;
    if (v[0] && v[1])
        first = (h[1].seq != h[0].seq && (int32_t)(h[1].seq - h[0].seq) > 0) ? 1u : 0u;
    else if (v[1])
        first = 1u;
    else if (!v[0])
        return -1;
    for (i = 0; i < 2; i++) {
        uint32_t c = i == 0 ? first : 1u - first;
        if (!v[c])
            continue;
        if (h[c].len > max)
            return -1;
        if (rvs_body(c, &h[c], dst) == 0)
            return (int)h[c].len;
    }
    return -1;
}

/* save len bytes into the copy that is not current, then read back. 0 on success; < 0 otherwise, the previous copy still in
 * charge (the new one has no commit record until its header is written) */
static int rvs_save(const uint8_t *src, uint32_t len)
{
    rvs_hdr_t a, b, h;
    uint8_t raw[RVS_HDR], chk[RVS_PAY_MAX];
    int va, vb;
    uint32_t cur, to, seq, base, off, i;
    if (len == 0u || len > RVS_PAY_MAX)
        return -1;
    va = rvs_head(0u, &a) == 0;
    vb = rvs_head(1u, &b) == 0;
    if (!va && !vb) {
        cur = 0xFFu;
        seq = 0u;
        to = 0u;                                 /* a first save goes to A */
    } else {
        cur = (vb && (!va || (int32_t)(b.seq - a.seq) > 0)) ? 1u : 0u;
        seq = cur ? b.seq : a.seq;
        to = 1u - cur;
    }
    base = rvs_sector(to);
    if (!rvs_inside(base, RVS_SECTOR))
        return -7;
    if (rvs_erase(base))
        return -2;
    for (off = 0; off < len; off += 256u) {
        uint32_t n = len - off > 256u ? 256u : len - off;
        if (rvs_prog(base + RVS_PAY_OFF + off, src + off, n))
            return -3;
    }
    h.magic = RVS_MAGIC;
    h.slot = (uint16_t)to;
    h.rsv16 = 0xFFFFu;
    h.seq = seq + 1u;
    h.len = len;
    h.crc = rvs_crc(src, len);
    h.rsv[0] = h.rsv[1] = 0xFFFFFFFFu;
    for (i = 0; i < RVS_HDR - 4u; i++)           /* the header's CRC over its first 28 bytes */
        raw[i] = ((uint8_t *)&h)[i];
    h.hcrc = rvs_crc(raw, RVS_HDR - 4u);
    if (rvs_prog(base, (const uint8_t *)&h, RVS_HDR))   /* the commit record, last */
        return -4;
    if (rvs_head(to, &b))                        /* read back: a failing part must not report saved */
        return -5;
    if (rvs_body(to, &b, chk) || b.seq != h.seq || b.len != len)
        return -6;
    return 0;
}
#endif
