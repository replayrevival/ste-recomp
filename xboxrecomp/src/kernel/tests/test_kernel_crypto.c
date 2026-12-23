/* SPDX-License-Identifier: MIT */
/* Standard test vectors for the kernel's Xc* crypto exports (kernel_crypto.c): SHA-1, HMAC-SHA1 (RFC 2202), RC4.
 * Build: see F:\GodzillaSTE_work\tuntest\build_crypto.bat */
#define _CRT_SECURE_NO_WARNINGS
#include "../kernel.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

void xbox_log(int level, int category, const char *fmt, ...) { (void)level; (void)category; (void)fmt; }

static int fails, checks;
static void hex(const UCHAR *p, int n, char *out) { int i; for (i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", p[i]); out[2 * n] = 0; }
#define CHECKHEX(got, n, want, what) do { char h_[128]; hex(got, n, h_); checks++; if (strcmp(h_, want)) { fails++; printf("FAIL %s: got %s want %s\n", what, h_, want); } } while (0)

int main(void)
{
    XBOX_SHA_CONTEXT c; UCHAR d[20]; UCHAR key[64]; XBOX_RC4_CONTEXT r; UCHAR buf[64]; int i;
    xbox_XcSHAInit(&c); xbox_XcSHAUpdate(&c, (const UCHAR *)"abc", 3); xbox_XcSHAFinal(&c, d);
    CHECKHEX(d, 20, "a9993e364706816aba3e25717850c26c9cd0d89d", "SHA1(abc)");
    xbox_XcSHAInit(&c); xbox_XcSHAUpdate(&c, (const UCHAR *)"", 0); xbox_XcSHAFinal(&c, d);
    CHECKHEX(d, 20, "da39a3ee5e6b4b0d3255bfef95601890afd80709", "SHA1(empty)");
    { const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"; xbox_XcSHAInit(&c); xbox_XcSHAUpdate(&c, (const UCHAR *)m, (ULONG)strlen(m)); xbox_XcSHAFinal(&c, d); CHECKHEX(d, 20, "84983e441c3bd26ebaae4aa1f95129e5e54670f1", "SHA1(448 bit)"); }
    { UCHAR big[1000]; memset(big, 'a', sizeof big); xbox_XcSHAInit(&c); for (i = 0; i < 1000; i++) xbox_XcSHAUpdate(&c, (const UCHAR *)"a", 1); xbox_XcSHAFinal(&c, d); xbox_XcSHAInit(&c); xbox_XcSHAUpdate(&c, big, 1000); xbox_XcSHAFinal(&c, buf); checks++; if (memcmp(d, buf, 20)) { fails++; printf("FAIL incremental vs one-shot\n"); } }
    /* RFC 2202 */
    memset(key, 0x0b, 20); xbox_XcHMAC(key, 20, (const UCHAR *)"Hi There", 8, NULL, 0, d); CHECKHEX(d, 20, "b617318655057264e28bc0b6fb378c8ef146be00", "HMAC RFC2202 #1");
    xbox_XcHMAC((const UCHAR *)"Jefe", 4, (const UCHAR *)"what do ya want ", 16, (const UCHAR *)"for nothing?", 12, d); CHECKHEX(d, 20, "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79", "HMAC RFC2202 #2 (data split in two buffers)");
    memset(key, 0xaa, 20); memset(buf, 0xdd, 50); xbox_XcHMAC(key, 20, buf, 50, NULL, 0, d); CHECKHEX(d, 20, "125d7342b9ac11cd91a39af48aa17b4f63f175d3", "HMAC RFC2202 #3");
    memset(key, 0xaa, 64); memset(key, 0xaa, 64); { UCHAR k80[80]; memset(k80, 0xaa, 80); xbox_XcHMAC(k80, 80, (const UCHAR *)"Test Using Larger Than Block-Size Key - Hash Key First", 54, NULL, 0, d); } CHECKHEX(d, 20, "aa4ae5e15272d00e95705637ce8a3b55ed402112", "HMAC RFC2202 #6 (80-byte key, hashed first)");
    /* RC4 */
    { UCHAR pt[9]; memcpy(pt, "Plaintext", 9); xbox_XcRC4Key(&r, 3, (const UCHAR *)"Key"); xbox_XcRC4Crypt(&r, 9, pt); CHECKHEX(pt, 9, "bbf316e8d940af0ad3", "RC4 Key/Plaintext"); }
    { UCHAR pt[5]; memcpy(pt, "pedia", 5); xbox_XcRC4Key(&r, 4, (const UCHAR *)"Wiki"); xbox_XcRC4Crypt(&r, 5, pt); CHECKHEX(pt, 5, "1021bf0420", "RC4 Wiki/pedia"); }
    { UCHAR pt[2], a[2]; memcpy(pt, "ab", 2); memcpy(a, "ab", 2); xbox_XcRC4Key(&r, 3, (const UCHAR *)"Key"); xbox_XcRC4Crypt(&r, 1, pt); xbox_XcRC4Crypt(&r, 1, pt + 1);
      { XBOX_RC4_CONTEXT r2; xbox_XcRC4Key(&r2, 3, (const UCHAR *)"Key"); xbox_XcRC4Crypt(&r2, 2, a); } checks++; if (memcmp(pt, a, 2)) { fails++; printf("FAIL RC4 stream continuity\n"); } }
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
