/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */

#include <string.h>
#include "m17tx.h"
#include "m17.h"
#include "m17tx_rrc.h"

typedef char m17tx_lsf_fits[(sizeof(lsf_t) <= sizeof(((m17tx_t *)0)->lsf)) ? 1 : -1];

uint32_t m17tx_room(const m17tx_ring_t *q) { return M17TX_RING - (q->w - q->r); }

static int push_frame(m17tx_ring_t *q, const int8_t f[M17TX_SYM_PER_FRAME])
{
    if (m17tx_room(q) < M17TX_SYM_PER_FRAME) return -2;
    uint32_t w = q->w;
    for (int i = 0; i < M17TX_SYM_PER_FRAME; i++) q->s[(w + (uint32_t)i) & (M17TX_RING - 1u)] = f[i];
    __atomic_store_n(&q->w, w + M17TX_SYM_PER_FRAME, __ATOMIC_RELEASE);
    return 0;
}

/* jak set_LSF z libm17 payload/lsf.c (ten plik nie wchodzi do M17.BIN -- czas, pozycja, zmienny przecinek) */
static int mk_lsf(lsf_t *l, const char *src, const char *dst, uint16_t type, const uint8_t *meta)
{
    if (encode_callsign_bytes(l->src, src) || encode_callsign_bytes(l->dst, dst)) return -1;
    l->type[0] = (uint8_t)(type >> 8); l->type[1] = (uint8_t)type;
    if (meta) memcpy(l->meta, meta, sizeof l->meta); else memset(l->meta, 0, sizeof l->meta);
    uint16_t c = LSF_CRC(l); l->crc[0] = (uint8_t)(c >> 8); l->crc[1] = (uint8_t)c;
    return 0;
}

int m17tx_begin(m17tx_t *t, m17tx_ring_t *q, const char *src, const char *dst, int can) { return m17tx_begin_m(t, q, src, dst, can, 0, 0); }
int m17tx_begin_m(m17tx_t *t, m17tx_ring_t *q, const char *src, const char *dst, int can, int sub, const uint8_t meta[14])
{
    lsf_t lsf;
    if (mk_lsf(&lsf, src, dst, (uint16_t)(M17_TYPE_STREAM | M17_TYPE_VOICE | M17_TYPE_CAN(can & 15) | ((sub & 3) << 5)), meta)) return -1;
    if (m17tx_room(q) < 2u * M17TX_SYM_PER_FRAME) return -2;
    memcpy(t->lsf, &lsf, sizeof lsf);
    t->fn = 0; t->lich = 0; t->started = 1;
    int8_t f[M17TX_SYM_PER_FRAME]; uint32_t n = 0;
    gen_preamble_i8(f, &n, PREAM_LSF); push_frame(q, f);
    gen_frame_i8(f, 0, FRAME_LSF, &lsf, 0, 0); push_frame(q, f);
    return 0;
}

int m17tx_set_meta(m17tx_t *t, int sub, const uint8_t meta[14])
{
    if (!t->started) return -3;
    if (t->lich) return -4;
    lsf_t l; memcpy(&l, t->lsf, sizeof l);
    l.type[1] = (uint8_t)((l.type[1] & ~0x60u) | ((unsigned)(sub & 3) << 5));
    if (meta) memcpy(l.meta, meta, sizeof l.meta); else memset(l.meta, 0, sizeof l.meta);
    uint16_t c = LSF_CRC(&l); l.crc[0] = (uint8_t)(c >> 8); l.crc[1] = (uint8_t)c;
    memcpy(t->lsf, &l, sizeof l);
    return 0;
}

int m17tx_voice(m17tx_t *t, m17tx_ring_t *q, const uint8_t d[16], int last)
{
    if (!t->started) return -3;
    if (m17tx_room(q) < M17TX_SYM_PER_FRAME) return -2;
    lsf_t lsf; memcpy(&lsf, t->lsf, sizeof lsf);
    int8_t f[M17TX_SYM_PER_FRAME];
    uint16_t fn = (uint16_t)((t->fn & 0x7FFFu) | (last ? 0x8000u : 0u));
    gen_frame_i8(f, d, FRAME_STR, &lsf, t->lich, fn);
    push_frame(q, f);
    t->fn = (uint16_t)((t->fn + 1u) & 0x7FFFu);
    t->lich = (uint8_t)(t->lich == 5 ? 0 : t->lich + 1);
    return 0;
}

int m17tx_end(m17tx_t *t, m17tx_ring_t *q)
{
    if (m17tx_room(q) < M17TX_SYM_PER_FRAME) return -2;
    int8_t f[M17TX_SYM_PER_FRAME]; uint32_t n = 0;
    gen_eot_i8(f, &n); push_frame(q, f);
    t->started = 0;
    return 0;
}

void m17tx_shaper_init(m17tx_shaper_t *sh) { memset(sh, 0, sizeof *sh); }

static int8_t take(m17tx_shaper_t *sh, m17tx_ring_t *q, int *n)
{
    uint32_t r = q->r;
    if (__atomic_load_n(&q->w, __ATOMIC_ACQUIRE) == r) { sh->under++; return 0; }
    int8_t s = q->s[r & (M17TX_RING - 1u)];
    q->r = r + 1u; (*n)++;
    return s;
}

int m17tx_shape36(m17tx_shaper_t *sh, m17tx_ring_t *q, int16_t out[36], int32_t amp)
{
    int n = 0;
    while (sh->fill < 5) {                          /* start: okno s[m-4..m+4] z m = 0, przyszle s[0..4] */
        for (int i = 0; i < 8; i++) sh->win[i] = sh->win[i + 1];
        sh->win[8] = take(sh, q, &n);
        sh->fill++;
    }
    for (int i = 0; i < 36; i++) {
        int p = sh->ph;
        int32_t y = 0;                              /* y = sum s[m+d] * h[p + 40 - 10 d], d = -4..4 */
        for (int d = -4; d <= 4; d++) {
            int k = p + 40 - 10 * d;
            if (k >= 0 && k <= 80) y += (int32_t)sh->win[d + 4] * m17tx_rrc[k];
        }
        int32_t v = (int32_t)(((int64_t)y * amp) >> 14);
        out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        if (++sh->ph == 10) {
            sh->ph = 0;
            for (int j = 0; j < 8; j++) sh->win[j] = sh->win[j + 1];
            sh->win[8] = take(sh, q, &n);
        }
    }
    return n;
}

int m17tx_shape36_peq(m17tx_shaper_t *sh, m17tx_ring_t *q, int16_t out[36], int32_t amp, const int16_t *tab, int W)
{
    int n = 0;
    if (W < 1 || W > (int)sizeof sh->win) W = (int)sizeof sh->win;
    for (int i = 0; i < 36; i++) {
        if (sh->ph == 0) {                          /* nowy symbol na koncu okna: win[W-1] = s[m] (najnowszy) */
            for (int j = 0; j + 1 < W; j++) sh->win[j] = sh->win[j + 1];
            sh->win[W - 1] = take(sh, q, &n);
        }
        int p = sh->ph;
        int32_t y = 0;                              /* y = sum_d win[d] * tab[p + 10 (W-1-d)] */
        for (int d = 0; d < W; d++) { int8_t sv = sh->win[d]; if (sv) y += sv * tab[p + 10 * (W - 1 - d)]; }
        int32_t v = (int32_t)(((int64_t)y * amp) >> 14);
        out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        if (++sh->ph == 10) sh->ph = 0;
    }
    return n;
}

int m17tx_shape36_peqi(m17tx_shaper_t *sh, m17tx_ring_t *q, int16_t out[36], int32_t amp, const int16_t *tab, int W, int32_t P)
{
    int n = 0;
    if (W < 1 || W > (int)sizeof sh->win) W = (int)sizeof sh->win;
    for (int i = 0; i < 36; i++) {
        if (sh->ph == 0) {
            for (int j = 0; j + 1 < W; j++) sh->win[j] = sh->win[j + 1];
            sh->win[W - 1] = take(sh, q, &n);
        }
        int p = sh->ph;
        int32_t y = 0;
        for (int d = 0; d < W; d++) { int8_t sv = sh->win[d]; if (sv) y += sv * tab[p + 10 * (W - 1 - d)]; }
        sh->acc = (int32_t)(((int64_t)sh->acc * P + 32768) >> 16) + (int32_t)(((int64_t)y * amp + 8192) >> 14);   /* zaokraglenie: obciecie dawalo -0,5 na probke = -191 stalej po calce */
        int32_t v = sh->acc;
        out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        if (++sh->ph == 10) sh->ph = 0;
    }
    return n;
}
