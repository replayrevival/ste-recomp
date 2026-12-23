/* SPDX-License-Identifier: MIT */
/*
 * kernel_des.c -- DES / 3DES (EDE) for the kernel's XcKeyTable / XcBlockCrypt / XcBlockCryptCBC / XcDESKeyParity exports.
 * Own implementation of the public DES algorithm (FIPS 46-3), bit-oriented and unoptimised on purpose (a few hundred blocks per second at most).
 * Key table layout: 16 subkeys of 6 bytes stored as 8 bytes each (128 bytes per DES key; 3DES = 3 x 128 = 384 bytes), our own layout:
 * the title only passes the table back to us.
 * Test vector (FIPS / classic): key 133457799BBCDFF1, plain 0123456789ABCDEF -> cipher 85E813540F0AB405 (tests/test_kernel_des.c).
 */
#include "kernel_des.h"
#include <string.h>

static const uint8_t IP[64] = { 58,50,42,34,26,18,10,2, 60,52,44,36,28,20,12,4, 62,54,46,38,30,22,14,6, 64,56,48,40,32,24,16,8,
                                57,49,41,33,25,17,9,1, 59,51,43,35,27,19,11,3, 61,53,45,37,29,21,13,5, 63,55,47,39,31,23,15,7 };
static const uint8_t FP[64] = { 40,8,48,16,56,24,64,32, 39,7,47,15,55,23,63,31, 38,6,46,14,54,22,62,30, 37,5,45,13,53,21,61,29,
                                36,4,44,12,52,20,60,28, 35,3,43,11,51,19,59,27, 34,2,42,10,50,18,58,26, 33,1,41,9,49,17,57,25 };
static const uint8_t E[48] = { 32,1,2,3,4,5, 4,5,6,7,8,9, 8,9,10,11,12,13, 12,13,14,15,16,17, 16,17,18,19,20,21, 20,21,22,23,24,25, 24,25,26,27,28,29, 28,29,30,31,32,1 };
static const uint8_t P[32] = { 16,7,20,21,29,12,28,17, 1,15,23,26,5,18,31,10, 2,8,24,14,32,27,3,9, 19,13,30,6,22,11,4,25 };
static const uint8_t PC1[56] = { 57,49,41,33,25,17,9, 1,58,50,42,34,26,18, 10,2,59,51,43,35,27, 19,11,3,60,52,44,36,
                                 63,55,47,39,31,23,15, 7,62,54,46,38,30,22, 14,6,61,53,45,37,29, 21,13,5,28,20,12,4 };
static const uint8_t PC2[48] = { 14,17,11,24,1,5, 3,28,15,6,21,10, 23,19,12,4,26,8, 16,7,27,20,13,2, 41,52,31,37,47,55, 30,40,51,45,33,48, 44,49,39,56,34,53, 46,42,50,36,29,32 };
static const uint8_t SHIFTS[16] = { 1,1,2,2,2,2,2,2,1,2,2,2,2,2,2,1 };
static const uint8_t SBOX[8][64] = {
 { 14,4,13,1,2,15,11,8,3,10,6,12,5,9,0,7, 0,15,7,4,14,2,13,1,10,6,12,11,9,5,3,8, 4,1,14,8,13,6,2,11,15,12,9,7,3,10,5,0, 15,12,8,2,4,9,1,7,5,11,3,14,10,0,6,13 },
 { 15,1,8,14,6,11,3,4,9,7,2,13,12,0,5,10, 3,13,4,7,15,2,8,14,12,0,1,10,6,9,11,5, 0,14,7,11,10,4,13,1,5,8,12,6,9,3,2,15, 13,8,10,1,3,15,4,2,11,6,7,12,0,5,14,9 },
 { 10,0,9,14,6,3,15,5,1,13,12,7,11,4,2,8, 13,7,0,9,3,4,6,10,2,8,5,14,12,11,15,1, 13,6,4,9,8,15,3,0,11,1,2,12,5,10,14,7, 1,10,13,0,6,9,8,7,4,15,14,3,11,5,2,12 },
 { 7,13,14,3,0,6,9,10,1,2,8,5,11,12,4,15, 13,8,11,5,6,15,0,3,4,7,2,12,1,10,14,9, 10,6,9,0,12,11,7,13,15,1,3,14,5,2,8,4, 3,15,0,6,10,1,13,8,9,4,5,11,12,7,2,14 },
 { 2,12,4,1,7,10,11,6,8,5,3,15,13,0,14,9, 14,11,2,12,4,7,13,1,5,0,15,10,3,9,8,6, 4,2,1,11,10,13,7,8,15,9,12,5,6,3,0,14, 11,8,12,7,1,14,2,13,6,15,0,9,10,4,5,3 },
 { 12,1,10,15,9,2,6,8,0,13,3,4,14,7,5,11, 10,15,4,2,7,12,9,5,6,1,13,14,0,11,3,8, 9,14,15,5,2,8,12,3,7,0,4,10,1,13,11,6, 4,3,2,12,9,5,15,10,11,14,1,7,6,0,8,13 },
 { 4,11,2,14,15,0,8,13,3,12,9,7,5,10,6,1, 13,0,11,7,4,9,1,10,14,3,5,12,2,15,8,6, 1,4,11,13,12,3,7,14,10,15,6,8,0,5,9,2, 6,11,13,8,1,4,10,7,9,5,0,15,14,2,3,12 },
 { 13,2,8,4,6,15,11,1,10,9,3,14,5,0,12,7, 1,15,13,8,10,3,7,4,12,5,6,11,0,14,9,2, 7,11,4,1,9,12,14,2,0,6,10,13,15,3,5,8, 2,1,14,7,4,10,8,13,15,12,9,0,3,5,6,11 }
};

/* bit helpers: bit 1 is the most significant bit of byte 0 */
static int getbit(const uint8_t *b, int n) { return (b[(n - 1) >> 3] >> (7 - ((n - 1) & 7))) & 1; }
static void putbit(uint8_t *b, int n, int v) { if (v) b[(n - 1) >> 3] |= (uint8_t)(0x80 >> ((n - 1) & 7)); else b[(n - 1) >> 3] &= (uint8_t)~(0x80 >> ((n - 1) & 7)); }

void des_set_odd_parity(uint8_t *key, unsigned n)
{
    unsigned i; for (i = 0; i < n; i++) { uint8_t b = key[i] & 0xFE, p = b; p ^= p >> 4; p ^= p >> 2; p ^= p >> 1; key[i] = (uint8_t)(b | ((p & 1) ? 0 : 1)); }
}

void des_key_schedule(uint8_t sub[DES_TABLE_BYTES], const uint8_t key[8])
{
    uint8_t cd[7]; uint8_t c[28], d[28]; int r, i;
    memset(cd, 0, sizeof cd);
    for (i = 0; i < 56; i++) putbit(cd, i + 1, getbit(key, PC1[i]));
    for (i = 0; i < 28; i++) { c[i] = (uint8_t)getbit(cd, i + 1); d[i] = (uint8_t)getbit(cd, i + 29); }
    for (r = 0; r < 16; r++) {
        int s, t; uint8_t cc[56], out[8];
        for (s = 0; s < SHIFTS[r]; s++) { uint8_t c0 = c[0], d0 = d[0]; for (t = 0; t < 27; t++) { c[t] = c[t + 1]; d[t] = d[t + 1]; } c[27] = c0; d[27] = d0; }
        for (t = 0; t < 28; t++) { cc[t] = c[t]; cc[t + 28] = d[t]; }
        memset(out, 0, sizeof out);
        for (t = 0; t < 48; t++) putbit(out, t + 1, cc[PC2[t] - 1]);
        memcpy(sub + 8 * r, out, 8);
    }
}

static void des_block(uint8_t out[8], const uint8_t in[8], const uint8_t sub[DES_TABLE_BYTES], int decrypt)
{
    uint8_t blk[8], l[4], r[4], nr[4], ex[8], fo[4], t4[4]; int round, i, j;
    memset(blk, 0, 8);
    for (i = 0; i < 64; i++) putbit(blk, i + 1, getbit(in, IP[i]));
    memcpy(l, blk, 4); memcpy(r, blk + 4, 4);
    for (round = 0; round < 16; round++) {
        const uint8_t *k = sub + 8 * (decrypt ? 15 - round : round);
        memset(ex, 0, 8);
        for (i = 0; i < 48; i++) putbit(ex, i + 1, getbit(r, E[i]));
        for (i = 0; i < 6; i++) ex[i] ^= k[i];
        memset(t4, 0, 4);
        for (j = 0; j < 8; j++) {
            int b6 = 0, row, col, v;
            for (i = 0; i < 6; i++) b6 = (b6 << 1) | getbit(ex, j * 6 + i + 1);
            row = ((b6 >> 4) & 2) | (b6 & 1); col = (b6 >> 1) & 15; v = SBOX[j][row * 16 + col];
            for (i = 0; i < 4; i++) putbit(t4, j * 4 + i + 1, (v >> (3 - i)) & 1);
        }
        memset(fo, 0, 4);
        for (i = 0; i < 32; i++) putbit(fo, i + 1, getbit(t4, P[i]));
        for (i = 0; i < 4; i++) nr[i] = (uint8_t)(l[i] ^ fo[i]);
        memcpy(l, r, 4); memcpy(r, nr, 4);
    }
    memcpy(blk, r, 4); memcpy(blk + 4, l, 4);          /* swap halves */
    memset(out, 0, 8);
    for (i = 0; i < 64; i++) putbit(out, i + 1, getbit(blk, FP[i]));
}

void des_ecb_block(uint8_t out[8], const uint8_t in[8], const uint8_t table[DES_TABLE_BYTES], int decrypt) { des_block(out, in, table, decrypt); }

void des3_ecb_block(uint8_t out[8], const uint8_t in[8], const uint8_t table[3 * DES_TABLE_BYTES], int decrypt)
{
    uint8_t a[8], b[8];
    if (!decrypt) { des_block(a, in, table, 0); des_block(b, a, table + DES_TABLE_BYTES, 1); des_block(out, b, table + 2 * DES_TABLE_BYTES, 0); }
    else          { des_block(a, in, table + 2 * DES_TABLE_BYTES, 1); des_block(b, a, table + DES_TABLE_BYTES, 0); des_block(out, b, table, 1); }
}
