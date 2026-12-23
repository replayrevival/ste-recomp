/* SPDX-License-Identifier: MIT */
#ifndef KERNEL_BIGNUM_H
#define KERNEL_BIGNUM_H
#include <stdint.h>
/* result = base ^ exponent mod modulus; little-endian arrays of n 32-bit limbs (n <= 64). Returns 1 on success, 0 on bad arguments (zero modulus / n out of range). result may alias base. */
int bn_modexp(uint32_t *result, const uint32_t *base, const uint32_t *exponent, const uint32_t *modulus, unsigned n);
#endif
