/* SPDX-License-Identifier: MIT */
#ifndef KERNEL_DES_H
#define KERNEL_DES_H
#include <stdint.h>
#define DES_TABLE_BYTES 128     /* 16 subkeys x 8 bytes; 3DES uses three tables (384 bytes) */
void des_set_odd_parity(uint8_t *key, unsigned n);
void des_key_schedule(uint8_t table[DES_TABLE_BYTES], const uint8_t key[8]);
void des_ecb_block(uint8_t out[8], const uint8_t in[8], const uint8_t table[DES_TABLE_BYTES], int decrypt);
void des3_ecb_block(uint8_t out[8], const uint8_t in[8], const uint8_t table[3 * DES_TABLE_BYTES], int decrypt);   /* EDE: E(k1) D(k2) E(k3) */
#endif
