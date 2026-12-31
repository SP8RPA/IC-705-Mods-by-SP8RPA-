/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */

#ifndef M17TX_H
#define M17TX_H
#include <stdint.h>

#define M17TX_SYM_PER_FRAME 192
#define M17TX_RING 2048u                          /* symboli (potega 2): ~0,43 s przy 4800 Bd */

typedef struct {
    int8_t s[M17TX_RING];
    volatile uint32_t w, r;
} m17tx_ring_t;

typedef struct {
    uint8_t lsf[30];                              /* lsf_t libm17 (dst 6, src 6, type 2, meta 14, crc 2) */
    uint16_t fn;
    uint8_t lich;                                 /* 0..5 */
    int started;
} m17tx_t;

typedef struct {
    int8_t win[112];
    uint8_t ph;                                   /* probka w symbolu 0..9 */
    uint8_t fill;                                 /* ile symboli w oknie po starcie */
    uint32_t under;                               /* braki symboli (pierscien pusty) */
    int32_t acc;
} m17tx_shaper_t;

/* 0 = OK; -1 zly znak (dluzszy niz 9 znakow). can = Channel Access Number 0..15. */
int  m17tx_begin(m17tx_t *t, m17tx_ring_t *q, const char *src, const char *dst, int can);

int  m17tx_begin_m(m17tx_t *t, m17tx_ring_t *q, const char *src, const char *dst, int can, int sub, const uint8_t meta[14]);
/* 16 B ladunku (2 ramki Codec 2 3200); last = ostatnia ramka (EOS w numerze). 0 = OK, -2 brak miejsca. */
int  m17tx_voice(m17tx_t *t, m17tx_ring_t *q, const uint8_t d[16], int last);
/* EOT (koniec transmisji). 0 = OK, -2 brak miejsca. */
int  m17tx_end(m17tx_t *t, m17tx_ring_t *q);
uint32_t m17tx_room(const m17tx_ring_t *q);       /* wolne miejsce w symbolach */

void m17tx_shaper_init(m17tx_shaper_t *sh);

int  m17tx_shape36(m17tx_shaper_t *sh, m17tx_ring_t *q, int16_t out[36], int32_t amp);

int  m17tx_shape36_peq(m17tx_shaper_t *sh, m17tx_ring_t *q, int16_t out[36], int32_t amp, const int16_t *tab, int W);

int m17tx_shape36_peqi(m17tx_shaper_t *sh, m17tx_ring_t *q, int16_t out[36], int32_t amp, const int16_t *tab, int W, int32_t P);

int m17tx_set_meta(m17tx_t *t, int sub, const uint8_t meta[14]);   /* GUI G-1: nowe META na granicy superramki (lich == 0) */
#endif

