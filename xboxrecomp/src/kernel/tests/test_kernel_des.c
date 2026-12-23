/* SPDX-License-Identifier: MIT */
/* DES / 3DES test vectors for kernel_des.c. */
#define _CRT_SECURE_NO_WARNINGS
#include "../kernel_des.h"
#include <stdio.h>
#include <string.h>
static int fails, checks;
static void hex(const uint8_t *p, int n, char *o) { int i; for (i = 0; i < n; i++) sprintf(o + 2 * i, "%02X", p[i]); o[2 * n] = 0; }
static void unhex(const char *s, uint8_t *o) { unsigned v; while (sscanf(s, "%2x", &v) == 1) { *o++ = (uint8_t)v; s += 2; } }
#define CH(got, want, what) do { char h_[64]; hex(got, 8, h_); checks++; if (strcmp(h_, want)) { fails++; printf("FAIL %s: got %s want %s\n", what, h_, want); } } while (0)
int main(void)
{
    uint8_t k[24], pt[8], ct[8], back[8], tab[3 * DES_TABLE_BYTES];
    /* classic worked example (Stallings / FIPS): */
    unhex("133457799BBCDFF1", k); unhex("0123456789ABCDEF", pt);
    des_key_schedule(tab, k); des_ecb_block(ct, pt, tab, 0); CH(ct, "85E813540F0AB405", "DES 133457799BBCDFF1");
    des_ecb_block(back, ct, tab, 1); CH(back, "0123456789ABCDEF", "DES decrypt");
    /* NBS variable plaintext/key vectors */
    unhex("0101010101010101", k); unhex("8000000000000000", pt); des_key_schedule(tab, k); des_ecb_block(ct, pt, tab, 0); CH(ct, "95F8A5E5DD31D900", "DES VarPT 1");
    unhex("0101010101010101", k); unhex("4000000000000000", pt); des_key_schedule(tab, k); des_ecb_block(ct, pt, tab, 0); CH(ct, "DD7F121CA5015619", "DES VarPT 2");
    unhex("8001010101010101", k); unhex("0000000000000000", pt); des_key_schedule(tab, k); des_ecb_block(ct, pt, tab, 0); CH(ct, "95A8D72813DAA94D", "DES VarKey 1");
    unhex("7CA110454A1A6E57", k); unhex("01A1D6D039776742", pt); des_key_schedule(tab, k); des_ecb_block(ct, pt, tab, 0); CH(ct, "690F5B0D9A26939B", "DES 7CA110454A1A6E57");
    /* 3DES with k1=k2=k3 equals single DES */
    unhex("133457799BBCDFF1", k); memcpy(k + 8, k, 8); memcpy(k + 16, k, 8); unhex("0123456789ABCDEF", pt);
    des_key_schedule(tab, k); des_key_schedule(tab + DES_TABLE_BYTES, k + 8); des_key_schedule(tab + 2 * DES_TABLE_BYTES, k + 16);
    des3_ecb_block(ct, pt, tab, 0); CH(ct, "85E813540F0AB405", "3DES k1=k2=k3");
    /* 3DES EDE, three keys (NIST SP 800-67 sample: key 0123456789ABCDEF 23456789ABCDEF01 456789ABCDEF0123, plain "The qufck brown fox jump" first block) */
    unhex("0123456789ABCDEF23456789ABCDEF01456789ABCDEF0123", k);
    des_key_schedule(tab, k); des_key_schedule(tab + DES_TABLE_BYTES, k + 8); des_key_schedule(tab + 2 * DES_TABLE_BYTES, k + 16);
    memcpy(pt, "The qufc", 8); des3_ecb_block(ct, pt, tab, 0); CH(ct, "A826FD8CE53B855F", "3DES SP800-67 block 1");
    des3_ecb_block(back, ct, tab, 1); checks++; if (memcmp(back, pt, 8)) { fails++; printf("FAIL 3DES roundtrip\n"); }
    /* parity */
    { uint8_t kk[8]; unhex("0000000000000000", kk); des_set_odd_parity(kk, 8); CH(kk, "0101010101010101", "odd parity of zeros"); unhex("FFFFFFFFFFFFFFFF", kk); des_set_odd_parity(kk, 8); CH(kk, "FEFEFEFEFEFEFEFE", "odd parity of FF"); }
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
