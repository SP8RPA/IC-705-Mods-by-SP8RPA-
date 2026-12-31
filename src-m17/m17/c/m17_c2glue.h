/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
/* m17_c2glue — dekoder glosu M17 (Codec 2 3200) dla modulu radia; opis w m17_c2glue.c. */
#ifndef M17_C2GLUE_H
#define M17_C2GLUE_H
#include <stdint.h>
#define M17C2_SAMPLES 320                     /* jedna ramka M17 = 40 ms = 320 probek 8 kHz */
#define M17C2_STACK   20480u                  /* wlasny stos dekodera (ze sterty); m17_app_stack.py sprawdza zapas */
int m17c2_init(void *(*alloc)(uint32_t n));  /* 1 = gotowy (pamiec ze sterty gospodarza) */
void m17c2_set_poll(void (*f)(void));
void m17c2_set_pf(int on);
void m17c2_decode(const uint8_t pay[16], int16_t out[M17C2_SAMPLES]);
void m17c2_encode(const int16_t in[M17C2_SAMPLES], uint8_t pay[16]);
uint32_t m17c2_stack_used(void);          /* najwieksze zajecie stosu dekodera dotad (wzor 0xA5) */
void m17c2_dec_reset(void);               /* #351: stan dekodera jak po init -- wola voice_step przed 1. ramka sesji */
#endif
