/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */

#include <stddef.h>
#include <stdint.h>
#include "codec2.h"
#include "m17_c2glue.h"

static void *(*g_alloc)(uint32_t n);

void *c2_malloc(size_t n) { return g_alloc ? g_alloc((uint32_t)n) : 0; }
void *c2_calloc(size_t n, size_t m)
{
    uint8_t *p = c2_malloc(n * m);
    if (p) for (size_t i = 0; i < n * m; i++) p[i] = 0;
    return p;
}
void c2_free(void *p) { (void)p; }                  /* dekoder zyje do wylaczenia radia */

#ifndef M17C2_HOST
size_t fwrite(const void *p, size_t s, size_t n, void *f) { (void)p; (void)s; (void)f; return n; }
size_t fread(void *p, size_t s, size_t n, void *f) { (void)p; (void)s; (void)n; (void)f; return 0; }
void *fopen(const char *name, const char *mode) { (void)name; (void)mode; return 0; }   /* brak plikow: wczytanie ksiazek z pliku (tryb 700C) odpada */
int fclose(void *f) { (void)f; return 0; }
#endif

/* --- matematyka (float, VFP); dokladnosc sprawdzana na komputerze wzgledem libm --- */
#ifndef M17C2_LIBM                 /* M17C2_LIBM: wzorzec na komputerze, sama libm */
float logf(float x);
float sqrtf(float x);
float floorf(float x) { float i = (float)(int32_t)x; return i > x ? i - 1.0f : i; }    /* |x| < 2^31 */
float ceilf(float x) { float i = (float)(int32_t)x; return i < x ? i + 1.0f : i; }
double round(double x) { return x < 0 ? -(double)(int32_t)(-x + 0.5) : (double)(int32_t)(x + 0.5); }   /* |x| < 2^31 */

/* e^x = 2^k * e^r, |r| <= ln2/2, szereg do r^7 (blad wzgl. < 2e-7) */
float expf(float x)
{
    if (x > 88.0f) x = 88.0f;
    if (x < -87.0f) return 0.0f;
    float t = x * 1.44269504f;
    int32_t k = (int32_t)(t < 0 ? t - 0.5f : t + 0.5f);
    float r = x - (float)k * 0.693145752f - (float)k * 1.42860677e-6f;
    float p = 1.0f + r * (1.0f + r * (0.5f + r * (1.0f / 6 + r * (1.0f / 24 + r * (1.0f / 120 + r * (1.0f / 720 + r / 5040))))));
    union { float f; uint32_t u; } v = { p };
    v.u += (uint32_t)k << 23;
    return v.f;
}
float powf(float x, float y)
{
    if (x == 0.0f) return y == 0.0f ? 1.0f : 0.0f;
    if (x < 0.0f) {                                      /* tylko calkowite y (jak w libm) */
        int32_t iy = (int32_t)y; float m = expf(y * logf(-x));
        return (iy & 1) ? -m : m;
    }
    return expf(y * logf(x));
}
double pow(double x, double y) { return (double)powf((float)x, (float)y); }

/* atan na [0,1] (minimax, blad < 1e-5 rad), rozszerzony na cala plaszczyzne */
static float atan01(float z)
{
    float z2 = z * z;
    return z * (0.99997726f + z2 * (-0.33262347f + z2 * (0.19354346f + z2 * (-0.11643287f + z2 * (0.05265332f + z2 * -0.01172120f)))));
}
float atan2f(float y, float x)
{
    const float PI_F = 3.14159265f;
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax == 0.0f && ay == 0.0f) return 0.0f;
    float a = ay <= ax ? atan01(ay / ax) : PI_F / 2 - atan01(ax / ay);
    if (x < 0) a = PI_F - a;
    return y < 0 ? -a : a;
}
float acosf(float x)
{
    if (x > 1.0f) x = 1.0f; else if (x < -1.0f) x = -1.0f;
    return atan2f(sqrtf((1.0f - x) * (1.0f + x)), x);
}

#endif

/* --- interfejs dla modulu --- */

static struct CODEC2 *g_c2;
static uint8_t *g_stk;
static const uint8_t *g_pay;
static int16_t *g_out;

static void (*g_poll)(void);
void m17c2_set_poll(void (*f)(void)) { g_poll = f; }

void m17c2_set_pf(int on) { if (g_c2) codec2_set_lpc_post_filter(g_c2, on ? 1 : 0, 1, 0.2f, 0.5f); }
void m17c2_poll(void) { if (g_poll) g_poll(); }
static void do_create(void) { g_c2 = codec2_create(CODEC2_MODE_3200); }
static void do_decode(void) { codec2_decode(g_c2, g_out, g_pay); codec2_decode(g_c2, g_out + 160, g_pay + 8); }

static const int16_t *g_in; static uint8_t *g_enc;
static void do_encode(void) { codec2_encode(g_c2, g_enc, (short *)g_in); m17c2_poll(); codec2_encode(g_c2, g_enc + 8, (short *)g_in + 160); }

#ifdef M17C2_HOST
static void on_stack(void (*fn)(void)) { fn(); }
#else
__attribute__((naked, noinline)) static void on_stack_at(void (*fn)(void), uint32_t sp_top)
{
    __asm__ volatile("push {r4, lr}\n"
                     "mov r4, sp\n"
                     "mov sp, r1\n"
                     "blx r0\n"
                     "mov sp, r4\n"
                     "pop {r4, pc}\n");
}
static void on_stack(void (*fn)(void)) { on_stack_at(fn, ((uint32_t)(uintptr_t)(g_stk + M17C2_STACK)) & ~7u); }
#endif

#include "codec2_internal.h"
#ifdef M17C2_HOST
void codec2_rand_set(unsigned long s) __attribute__((weak));   /* PC: systemowa libcodec2 (test #381 --stream) jej nie ma */
#else
void codec2_rand_set(unsigned long s);                         /* modul: zwykla deklaracja -- brak = blad laczenia, nie cichy brak resetu */
#endif
void m17c2_dec_reset(void)
{
    struct CODEC2 *c = g_c2;
    if (!c) return;
#ifndef M17C2_SESS_MUT_KEEP_SN              /* mutant: zostaw bufor nakladania okien z poprzedniej sesji */
    for (int i = 0; i < 2 * c->n_samp; i++) c->Sn_[i] = 0;
#endif
#ifndef M17C2_SESS_MUT_KEEP_PHASE           /* mutant: zostaw tor fazy pobudzenia */
    c->ex_phase = 0.0;
#endif
    c->bg_est = 0.0;
    for (int l = 1; l <= MAX_AMP; l++) c->prev_model_dec.A[l] = 0.0;
    c->prev_model_dec.Wo = TWO_PI / c->c2const.p_max;
    c->prev_model_dec.L = PI / c->prev_model_dec.Wo;
    c->prev_model_dec.voiced = 0;
    for (int i = 0; i < LPC_ORD; i++) c->prev_lsps_dec[i] = i * PI / (LPC_ORD + 1);
    c->prev_e_dec = 1;
    c->xq_dec[0] = c->xq_dec[1] = 0.0;
#ifndef M17C2_SESS_MUT_KEEP_RNG             /* mutant: zostaw stan PRNG */
#ifdef M17C2_HOST
    if (codec2_rand_set) codec2_rand_set(1);
#else
    codec2_rand_set(1);
#endif
#endif
}

int m17c2_init(void *(*alloc)(uint32_t n))
{
    if (g_c2) return 1;
    g_alloc = alloc;
    g_stk = alloc(M17C2_STACK);
    if (!g_stk) return 0;
    for (uint32_t i = 0; i < M17C2_STACK; i++) g_stk[i] = 0xA5;     /* wzor: zajetosc stosu (m17c2_stack_used) */
    on_stack(do_create);
    return g_c2 != 0;
}

void m17c2_decode(const uint8_t pay[16], int16_t out[M17C2_SAMPLES])
{
    if (!g_c2) { for (int i = 0; i < M17C2_SAMPLES; i++) out[i] = 0; return; }
    g_pay = pay; g_out = out;
    on_stack(do_decode);
}

void m17c2_encode(const int16_t in[M17C2_SAMPLES], uint8_t pay[16])
{
    if (!g_c2) { for (int i = 0; i < 16; i++) pay[i] = 0; return; }
    g_in = in; g_enc = pay;
    on_stack(do_encode);
}

uint32_t m17c2_stack_used(void)
{
    uint32_t i = 0;
    if (!g_stk) return 0;
    while (i < M17C2_STACK && g_stk[i] == 0xA5) i++;
    return M17C2_STACK - i;
}
