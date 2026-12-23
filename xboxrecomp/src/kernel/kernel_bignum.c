/* SPDX-License-Identifier: MIT */
/*
 * kernel_bignum.c -- modular exponentiation for the kernel's XcModExp export (the title's System Link key exchange is a Diffie-Hellman exchange
 * with a 768-bit modulus: XcModExp called with 24 dwords). Own implementation (Montgomery multiplication, CIOS form), little-endian arrays of 32-bit limbs.
 * result = base ^ exponent mod modulus, all numbers n limbs. The modulus must be odd (true for DH and RSA); an even modulus falls back to the slow binary method.
 * Test vectors computed with Python's pow(): tests/test_kernel_modexp.c.
 */
#include "kernel_bignum.h"
#include <string.h>

#define MAXN 64   /* up to 2048 bits */

static int ge(const uint32_t *a, const uint32_t *b, unsigned n) { int i; for (i = (int)n - 1; i >= 0; i--) { if (a[i] > b[i]) return 1; if (a[i] < b[i]) return 0; } return 1; }
static uint32_t sub_in_place(uint32_t *a, const uint32_t *b, unsigned n) { uint64_t br = 0; unsigned i; for (i = 0; i < n; i++) { uint64_t d = (uint64_t)a[i] - b[i] - br; a[i] = (uint32_t)d; br = (d >> 63) & 1; } return (uint32_t)br; }

/* r = (r * 2 + bit) mod m, with r < m on entry; returns nothing. Uses an extra carry limb. */
static void dbl_add_mod(uint32_t *r, int bit, const uint32_t *m, unsigned n)
{
    uint32_t carry = 0, c2; unsigned i;
    for (i = 0; i < n; i++) { c2 = r[i] >> 31; r[i] = (r[i] << 1) | carry; carry = c2; }
    r[0] |= (uint32_t)bit;
    if (carry || ge(r, m, n)) sub_in_place(r, m, n);
}

/* x mod m by binary long reduction (x has n limbs, m has n limbs) */
static void reduce(uint32_t *out, const uint32_t *x, const uint32_t *m, unsigned n)
{
    uint32_t r[MAXN]; int i, b; memset(r, 0, n * 4);
    for (i = (int)n - 1; i >= 0; i--) for (b = 31; b >= 0; b--) dbl_add_mod(r, (int)((x[i] >> b) & 1), m, n);
    memcpy(out, r, n * 4);
}

static uint32_t inv32(uint32_t a) { uint32_t x = a; int i; for (i = 0; i < 5; i++) x *= 2 - a * x; return x; }   /* a^-1 mod 2^32 for odd a */

/* Montgomery product: out = a * b * R^-1 mod m (R = 2^(32n)) */
static void mont_mul(uint32_t *out, const uint32_t *a, const uint32_t *b, const uint32_t *m, unsigned n, uint32_t ninv)
{
    uint32_t t[MAXN + 2]; unsigned i, j; memset(t, 0, sizeof t);
    for (i = 0; i < n; i++) {
        uint64_t c = 0; uint32_t mi; uint64_t s;
        for (j = 0; j < n; j++) { s = (uint64_t)t[j] + (uint64_t)a[j] * b[i] + c; t[j] = (uint32_t)s; c = s >> 32; }
        s = (uint64_t)t[n] + c; t[n] = (uint32_t)s; t[n + 1] = (uint32_t)(s >> 32);
        mi = t[0] * ninv;
        s = (uint64_t)t[0] + (uint64_t)mi * m[0]; c = s >> 32;
        for (j = 1; j < n; j++) { s = (uint64_t)t[j] + (uint64_t)mi * m[j] + c; t[j - 1] = (uint32_t)s; c = s >> 32; }
        s = (uint64_t)t[n] + c; t[n - 1] = (uint32_t)s; c = s >> 32;
        t[n] = t[n + 1] + (uint32_t)c; t[n + 1] = 0;
    }
    if (t[n] || ge(t, m, n)) sub_in_place(t, m, n);
    memcpy(out, t, n * 4);
}

/* slow path for an even modulus: square and multiply with shift-add multiplication */
static void mulmod_slow(uint32_t *out, const uint32_t *a, const uint32_t *b, const uint32_t *m, unsigned n)
{
    uint32_t r[MAXN]; int i, bt; memset(r, 0, n * 4);
    for (i = (int)n - 1; i >= 0; i--) for (bt = 31; bt >= 0; bt--) { uint32_t t[MAXN]; dbl_add_mod(r, 0, m, n); if ((b[i] >> bt) & 1) { uint32_t carry = 0; unsigned k; memcpy(t, r, n * 4); for (k = 0; k < n; k++) { uint64_t s = (uint64_t)t[k] + a[k] + carry; t[k] = (uint32_t)s; carry = (uint32_t)(s >> 32); } if (carry || ge(t, m, n)) sub_in_place(t, m, n); memcpy(r, t, n * 4); } }
    memcpy(out, r, n * 4);
}

int bn_modexp(uint32_t *result, const uint32_t *base, const uint32_t *exponent, const uint32_t *modulus, unsigned n)
{
    uint32_t b[MAXN], rr[MAXN], one[MAXN], x[MAXN], bm[MAXN], ninv; int i, bt; unsigned k;
    if (!n || n > MAXN) return 0;
    { unsigned nz = 0; for (k = 0; k < n; k++) nz |= modulus[k]; if (!nz) return 0; }
    reduce(b, base, modulus, n);
    if (!(modulus[0] & 1)) {                                   /* even modulus: slow generic path */
        memset(x, 0, n * 4); x[0] = 1; reduce(x, x, modulus, n);
        for (i = (int)n - 1; i >= 0; i--) for (bt = 31; bt >= 0; bt--) { mulmod_slow(x, x, x, modulus, n); if ((exponent[i] >> bt) & 1) mulmod_slow(x, x, b, modulus, n); }
        memcpy(result, x, n * 4); return 1;
    }
    ninv = (uint32_t)(0u - inv32(modulus[0]));                 /* -m^-1 mod 2^32 */
    /* rr = R^2 mod m = 2^(64n) mod m by repeated doubling */
    memset(rr, 0, n * 4); rr[0] = 1; reduce(rr, rr, modulus, n);
    for (k = 0; k < 64 * n; k++) dbl_add_mod(rr, 0, modulus, n);
    memset(one, 0, n * 4); one[0] = 1;
    mont_mul(bm, b, rr, modulus, n, ninv);                     /* base in Montgomery form */
    mont_mul(x, one, rr, modulus, n, ninv);                    /* 1 in Montgomery form */
    for (i = (int)n - 1; i >= 0; i--) for (bt = 31; bt >= 0; bt--) { mont_mul(x, x, x, modulus, n, ninv); if ((exponent[i] >> bt) & 1) mont_mul(x, x, bm, modulus, n, ninv); }
    mont_mul(result, x, one, modulus, n, ninv);                /* leave Montgomery form */
    return 1;
}
