/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */

#include <stddef.h>
#include <stdint.h>

#ifndef APPRT_HOST_MATH       /* na komputerze (test) tylko matematyka, reszta z glibc */
void *memcpy(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *a = d; const uint8_t *b = s;
    if (a < b) while (n--) *a++ = *b++; else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
void *memset(void *d, int c, size_t n) { uint8_t *p = d; while (n--) *p++ = (uint8_t)c; return d; }
int memcmp(const void *a, const void *b, size_t n) { const uint8_t *x = a, *y = b; for (; n; n--, x++, y++) if (*x != *y) return *x - *y; return 0; }
void __aeabi_memcpy(void *d, const void *s, size_t n) { memcpy(d, s, n); }
void __aeabi_memcpy4(void *d, const void *s, size_t n) { memcpy(d, s, n); }
void __aeabi_memcpy8(void *d, const void *s, size_t n) { memcpy(d, s, n); }
void __aeabi_memmove(void *d, const void *s, size_t n) { memmove(d, s, n); }
void __aeabi_memmove4(void *d, const void *s, size_t n) { memmove(d, s, n); }
void __aeabi_memset(void *d, size_t n, int c) { memset(d, c, n); }
void __aeabi_memclr(void *d, size_t n) { memset(d, 0, n); }
void __aeabi_memclr4(void *d, size_t n) { memset(d, 0, n); }
void __aeabi_memclr8(void *d, size_t n) { memset(d, 0, n); }
size_t strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) { } return r; }
char *strncpy(char *d, const char *s, size_t n) { size_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (uint8_t)*a - (uint8_t)*b; }
int strncmp(const char *a, const char *b, size_t n) { for (; n; n--, a++, b++) { if (*a != *b) return (uint8_t)*a - (uint8_t)*b; if (!*a) return 0; } return 0; }
char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
int atoi(const char *s) { int n = 0, g = 0; while (*s == ' ') s++; if (*s == '-' || *s == '+') g = *s++ == '-'; while (*s >= '0' && *s <= '9') n = n * 10 + *s++ - '0'; return g ? -n : n; }

/* dzielenie calkowite (Cortex-A9 bez udiv) */
typedef struct { uint32_t q, r; } qr32;
static qr32 ud32(uint32_t n, uint32_t d) { qr32 o = { 0, 0 }; for (int i = 31; i >= 0; i--) { o.r = (o.r << 1) | ((n >> i) & 1u); if (o.r >= d) { o.r -= d; o.q |= 1u << i; } } return o; }
uint32_t __aeabi_uidiv(uint32_t n, uint32_t d) { return ud32(n, d).q; }
int32_t __aeabi_idiv(int32_t n, int32_t d) { uint32_t q = ud32((uint32_t)(n < 0 ? -n : n), (uint32_t)(d < 0 ? -d : d)).q; return (n < 0) != (d < 0) ? -(int32_t)q : (int32_t)q; }
uint64_t __aeabi_uidivmod(uint32_t n, uint32_t d) { qr32 o = ud32(n, d); return (uint64_t)o.r << 32 | o.q; }
uint64_t __aeabi_idivmod(int32_t n, int32_t d)
{
    qr32 o = ud32((uint32_t)(n < 0 ? -n : n), (uint32_t)(d < 0 ? -d : d));
    int32_t q = (n < 0) != (d < 0) ? -(int32_t)o.q : (int32_t)o.q, r = n < 0 ? -(int32_t)o.r : (int32_t)o.r;
    return (uint64_t)(uint32_t)r << 32 | (uint32_t)q;
}

#endif

/* matematyka */
#define PI 3.14159265358979323846
double fabs(double x) { return x < 0 ? -x : x; }
double floor(double x) { int i = (int)x; return (double)(i > x ? i - 1 : i); }   /* |x| < 2^31 */
double sqrt(double x) { if (x <= 0) return 0; double r = x > 1 ? x : 1; for (int i = 0; i < 40; i++) r = 0.5 * (r + x / r); return r; }
float sqrtf(float x) { return (float)sqrt(x); }
double sin(double x)
{
    int k = (int)(x / (2 * PI)); x -= (double)k * 2 * PI;                   /* do (-2pi, 2pi) */
    if (x > PI) x -= 2 * PI; else if (x < -PI) x += 2 * PI;
    if (x > PI / 2) x = PI - x; else if (x < -PI / 2) x = -PI - x;
    double x2 = x * x, t = x, s = x;
    for (int i = 1; i < 12; i++) { t *= -x2 / ((2 * i) * (2 * i + 1)); s += t; }
    return s;
}
double cos(double x) { return sin(x + PI / 2); }
float sinf(float x) { return (float)sin(x); }
float cosf(float x) { return (float)cos(x); }
long lrintf(float x) { return (long)(x < 0 ? x - 0.5f : x + 0.5f); }
float fabsf(float x) { return x < 0 ? -x : x; }
/* log2 przez wykladnik + wielomian mantysy; blad < 1e-4 (wystarcza: widmo w krokach 0,5 dB) */
static float log2f_(float x)
{
    union { float f; uint32_t u; } v = { x };
    if (x <= 0) return -126.0f;
    int e = (int)((v.u >> 23) & 255) - 127;
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;      /* m w [1,2) */
    float m = v.f, y = (m - 1) / (m + 1), y2 = y * y;
    float l = 2.0f * y * (1 + y2 * (1.0f / 3 + y2 * (1.0f / 5 + y2 * (1.0f / 7 + y2 / 9))));
    return (float)e + l * 1.44269504f;
}
float log10f(float x) { return log2f_(x) * 0.30102999566f; }
float logf(float x) { return log2f_(x) * 0.69314718056f; }

#ifndef APPRT_HOST_MATH
/* atrapy: wydruki diagnostyczne ft8_lib/kiss_fft nie maja dokad isc; malloc nie jest
 * uzywany (pamiec od gospodarza), exit nie moze zatrzymac radia -- wraca. */
int printf(const char *f, ...) { (void)f; return 0; }
int fprintf(void *s, const char *f, ...) { (void)s; (void)f; return 0; }
void *malloc(size_t n) { (void)n; return 0; }
void free(void *p) { (void)p; }
void exit(int c) { (void)c; }
int abs(int x) { return x < 0 ? -x : x; }
char *stpcpy(char *d, const char *s) { while ((*d = *s++)) d++; return d; }
#endif

#ifndef APPRT_HOST_MATH
/* 64-bitowe dzielenie bez znaku (message.c: pakowanie znakow) -- AEABI zwraca iloraz
 * w r0:r1 i reszte w r2:r3, wiec opakowanie w asemblerze */
uint64_t app_uldiv(uint64_t n, uint64_t d, uint64_t *r)
{
    uint64_t q = 0, rem = 0;
    for (int i = 63; i >= 0; i--) { rem = (rem << 1) | ((n >> i) & 1u); if (rem >= d) { rem -= d; q |= 1ull << i; } }
    *r = rem;
    return q;
}
__attribute__((naked)) void __aeabi_uldivmod(void)
{
    __asm__ volatile("push {r4, lr}\n sub sp, sp, #16\n add r4, sp, #8\n str r4, [sp]\n bl app_uldiv\n"
                     " ldr r2, [sp, #8]\n ldr r3, [sp, #12]\n add sp, sp, #16\n pop {r4, pc}");
}
#endif
