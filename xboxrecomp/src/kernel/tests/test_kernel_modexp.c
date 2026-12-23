/* SPDX-License-Identifier: MIT */
/* XcModExp core (bn_modexp) against Python pow() vectors: odd and even moduli, 32..2048 bits, zero base/exponent, base larger than the modulus. */
#define _CRT_SECURE_NO_WARNINGS
#include "../kernel_bignum.h"
#include "modexp_vectors.h"
#include <stdio.h>
#include <string.h>
int main(void)
{
    unsigned i, nv = sizeof VECS / sizeof VECS[0], fails = 0;
    for (i = 0; i < nv; i++) {
        uint32_t out[64]; const vec_t *v = &VECS[i]; int ok;
        memset(out, 0xEE, sizeof out);
        ok = bn_modexp(out, v->b, v->e, v->m, v->n);
        if (!ok || memcmp(out, v->r, v->n * 4)) { fails++; printf("FAIL vector %u (n=%u)\n", i, v->n); }
    }
    { uint32_t z[1] = { 0 }, one[1] = { 1 }, out[1]; if (bn_modexp(out, one, one, z, 1)) { fails++; printf("FAIL zero modulus accepted\n"); } if (bn_modexp(out, one, one, one, 65)) { fails++; printf("FAIL n=65 accepted\n"); } }
    { uint32_t b[1] = { 7 }, e[1] = { 5 }, m[1] = { 13 }, a[1]; memcpy(a, b, 4); if (!bn_modexp(a, a, e, m, 1) || a[0] != 11) { fails++; printf("FAIL aliasing: got %u want 11\n", a[0]); } }   /* 7^5 mod 13 = 11 */
    printf("%u vectors + 3 extra, %u failures\n", nv, fails);
    return fails ? 1 : 0;
}
