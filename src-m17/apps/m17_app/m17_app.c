/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */

#include <stdint.h>
#include "../app_abi.h"
#include "m17rx.h"
#include "m17tx.h"
#include "m17tx_beep.h"
#include "m17_cal_ic705.h"
#include "m17_c2glue.h"

static const app_host_t *H;
static m17rx_t *R;
static uint32_t apos, ticks, sig, hlost, maxbl, nsamp;
static int mem_fail;

#define NHEARD 4
static struct { char call[10]; char dst[10]; uint32_t sec, frames; char txt[17]; } heard[NHEARD];   /* G-2: txt -- tekst/QTH z META */
static struct { char src[10], dst[10]; uint32_t frames, bad_errs10, last_tick; int via_lich; uint32_t good, mut; } cur;
int m17app_page;
static uint32_t frames_total, lsf_total, last_fn;
static int scroll;

static char *put(char *o, const char *s) { while (*s) *o++ = *s++; return o; }
static char *num(char *o, uint32_t v) { char t[11]; int n = 0; do t[n++] = (char)('0' + v % 10u); while (v /= 10u); while (n) *o++ = t[--n]; return o; }
static char *two(char *o, uint32_t v) { *o++ = (char)('0' + v / 10u % 10u); *o++ = (char)('0' + v % 10u); return o; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static void cpy(char *d, const char *s, int n) { int i = 0; for (; i < n - 1 && s[i]; i++) d[i] = s[i]; d[i] = 0; }

static uint32_t now_sec(void) { uint32_t s, smp; H->clock(&s, &smp); return s; }

static void heard_add(const char *src, const char *dst)
{
    int i;
    uint32_t fr = 0;
    for (i = 0; i < NHEARD; i++) if (heard[i].call[0] && same(heard[i].call, src)) break;
    if (i == NHEARD) i = NHEARD - 1; else fr = heard[i].frames;   /* ta sama stacja: licznik zostaje */
    char keep[17]; cpy(keep, heard[i < NHEARD ? i : NHEARD - 1].txt, 17);
    int was = i < NHEARD && heard[i].call[0] && same(heard[i].call, src);
    for (; i > 0; i--) heard[i] = heard[i - 1];          /* na gore listy */
    cpy(heard[0].call, src, 10); cpy(heard[0].dst, dst, 10);
    if (was) cpy(heard[0].txt, keep, 17); else heard[0].txt[0] = 0;   /* G-2: tekst tej samej stacji zostaje */
    heard[0].sec = now_sec(); heard[0].frames = fr;
}

/* --- glos: kolejka ladunkow (z on_event) -> Codec 2 w a_tick -> pierscien odtwarzania gospodarza --- */
#define PQ 32u
#define PLAY 8192u                              /* pierscien odtwarzania: 1,02 s, potega 2 */
#define PRE 640u                                /* zapas przy starcie strumienia: 80 ms ciszy */
static struct { uint16_t fn; uint8_t d[16]; uint8_t rs; } pq[PQ];   /* rs: 1. ramka po LSF (#351, zarzut 7933830335) */
static uint32_t v_nopf;
static uint32_t pq_w, pq_r, v_frames, v_gap, v_drop, v_dropp, v_mute, v_trim, v_lmax, v_lastfn = 0xFFFFFFFFu;

static uint32_t v_dreset;
static uint8_t dec_pend, dec_need;
#ifndef M17_CLIP
#define M17_CLIP 31000
#endif
#ifndef M17_MUTE_ERRS
#define M17_MUTE_ERRS 35.0f
#endif
static int16_t *pbuf;
static int voice_ok;                            /* 1 = gospodarz ABI >= 11 i dekoder gotowy */
static app_host_t *HW;                          /* te same uslugi, pola odtwarzania sa do zapisu */

static uint32_t play_free(void) { return PLAY - (HW->play_w - HW->play_r); }

static uint32_t pm_t = 0x80000000u;
static void play_put(const int16_t *x, uint32_t n)
{
    uint32_t w = HW->play_w;
    if (ticks - pm_t < 700u) x = 0;
    for (uint32_t i = 0; i < n; i++) pbuf[(w + i) & (PLAY - 1u)] = x ? x[i] : 0;
    __asm__ volatile("" ::: "memory");            /* probki przed licznikiem (jeden procesor) */
    HW->play_w = w + n;
}
static void beep(void)                          /* 0,3 s 1 kHz, wejscie i wyjscie 10 ms */
{
    static const int16_t q[8] = { 0, 4243, 6000, 4243, 0, -4243, -6000, -4243 };   /* 1 kHz przy 8 kHz */
    int16_t b[80];
    for (uint32_t k = 0; k < 2400u; k += 80u) {
        for (uint32_t i = 0; i < 80u; i++) {
            uint32_t t = k + i, g = t < 80u ? t : (t > 2320u ? 2400u - t : 80u);
            b[i] = (int16_t)(q[t & 7u] * (int32_t)g / 80);
        }
        play_put(b, 80);
    }
}

#define QUIET 320u
#define LAT_HI 1600u
static uint32_t v_quiet;
static void keep_quiet(void)
{
    if (!voice_ok || pq_r != pq_w) return;
    if (HW->play_w - HW->play_r < QUIET) { play_put(0, QUIET); v_quiet++; }
}
static void calc_poll(void *u);
static void voice_step(void)
{
    int16_t pcm[M17C2_SAMPLES];
    if (pq_r != pq_w) {

        { uint32_t lv = HW->play_w - HW->play_r; if (lv > v_lmax) v_lmax = lv; }
        if (pq[pq_r & (PQ - 1u)].rs) { pq[pq_r & (PQ - 1u)].rs = 0; dec_need = 1; }   /* #351: granica sesji zdjeta z kolejki */
        if (play_free() < M17C2_SAMPLES + PRE + 3u * M17C2_SAMPLES) { v_dropp++; pq_r++; return; }   /* tylko ta ramka */
        uint32_t fn = pq[pq_r & (PQ - 1u)].fn & 0x7FFFu;
        if (HW->play_w == HW->play_r) play_put(0, PRE);           /* poczatek albo przerwa: zapas */
        else if (v_lastfn != 0xFFFFFFFFu && fn > v_lastfn + 1u && fn <= v_lastfn + 4u)
            for (uint32_t g = v_lastfn + 1u; g < fn; g++) {
                if (HW->play_w - HW->play_r > LAT_HI) { v_trim++; continue; }   /* opoznienie duze: bez ciszy za luke */
                play_put(0, M17C2_SAMPLES); v_gap++;                            /* zgubiona ramka: cisza */
            }
        if (H->abi >= 13u) calc_poll(0);                          /* oddanie przed dekoderem glosu (~1 ms w radiu) */
        {
            extern uint32_t m17app_backlog2(void); static int pf = 1; int want = !(H->abi >= 13u && m17app_backlog2() > 640u);
            if (want != pf) { m17c2_set_pf(want); pf = want; if (!want) v_nopf++; }
        }
        if (dec_need) { m17c2_dec_reset(); dec_need = 0; v_dreset++; }   /* #351: reset przed 1. zdekodowana ramka sesji */
        m17c2_decode(pq[pq_r & (PQ - 1u)].d, pcm);

        int32_t pk = 0;
        for (uint32_t i = 0; i < M17C2_SAMPLES; i++) { int32_t a = pcm[i] < 0 ? -pcm[i] : pcm[i]; if (a > pk) pk = a; }
        if (pk > M17_CLIP) { v_mute++; play_put(0, M17C2_SAMPLES); } else
        play_put(pcm, M17C2_SAMPLES);
        v_lastfn = fn; v_frames++; pq_r++;
    }
    keep_quiet();
}

#define FRAME_SMP 384u
static uint32_t an_fn, an_pos, rj_fn, rj_pos, v_rej;
static int an_ok, rj_ok, eos_seen;
static int fn_fits(uint32_t fn0, uint32_t pos0, uint32_t fn, uint32_t pos)
{
    uint32_t k = (pos - pos0 + FRAME_SMP / 2u) / FRAME_SMP;
    return pos != pos0 && k >= 1u && k < 0x4000u && ((fn0 + k) & 0x7FFFu) == fn;
}
static uint32_t sess_pos; static int sess_ok;   /* Q3 #251: start biezacej sesji (pos LSF) */
static int fn_accept(const m17rx_event_t *e)
{
    uint32_t fn = e->fn & 0x7FFFu;
    if (eos_seen) { v_rej++; return 0; }
    if (!an_ok) {
        /* Q3 (#251): pierwsza ramka po resecie sesji musi lezec w/po starcie sesji (pos LSF).
           Spozniona ramka z poprzedniej sesji (pos < start) nie moze zostac kotwica nowej. */
        if (sess_ok && (int32_t)(e->pos - sess_pos) < 0) { rj_fn = fn; rj_pos = e->pos; rj_ok = 1; v_rej++; return 0; }
        an_fn = fn; an_pos = e->pos; an_ok = 1; rj_ok = 0;
        if (e->fn & 0x8000u) eos_seen = 1;
        return 1;
    }
    if (fn_fits(an_fn, an_pos, fn, e->pos) || (rj_ok && fn_fits(rj_fn, rj_pos, fn, e->pos))) {
        an_fn = fn; an_pos = e->pos; an_ok = 1; rj_ok = 0;
        if (e->fn & 0x8000u) eos_seen = 1;
        return 1;
    }
    rj_fn = fn; rj_pos = e->pos; rj_ok = 1; v_rej++;
    return 0;
}
static void fn_reset(void) { an_ok = rj_ok = eos_seen = 0; }
static void fn_session(uint32_t pos) { fn_reset(); sess_pos = pos; sess_ok = 1; }   /* Q3: LSF ustawia podloge sesji */
static void cap_lsf(void);

static char mtxt[53]; static uint8_t mt_have, mt_need;

void decode_callsign_bytes(char *outp, const uint8_t inp[6]);   /* libm17 */
static char mpos[7], mecd[20];
static uint32_t deg_sec(const uint8_t *b, uint32_t span)  /* 24 bity ze znakiem -> sekundy od -span stopni */
{
    int32_t r = (int32_t)((uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8) >> 8;
    if (r < -8388607) r = -8388607;
    uint32_t q = (uint32_t)(r + 8388607) * span, rs = (q % 8388607u) / 2330u;
    return q / 8388607u * 3600u + (rs > 3599u ? 3599u : rs);
}
static void meta_pos(const uint8_t *m)
{
    if (!(m[1] & 0x80u)) { mpos[0] = 0; return; }
    uint32_t lo = deg_sec(m + 6, 180u), la = deg_sec(m + 3, 90u);
    if (lo >= 360u * 3600u) lo = 360u * 3600u - 1u;
    if (la >= 180u * 3600u) la = 180u * 3600u - 1u;
    mpos[0] = (char)('A' + lo / 72000u); mpos[1] = (char)('A' + la / 36000u);
    mpos[2] = (char)('0' + lo % 72000u / 7200u); mpos[3] = (char)('0' + la % 36000u / 3600u);
    mpos[4] = (char)('a' + lo % 7200u / 300u); mpos[5] = (char)('a' + la % 3600u / 150u); mpos[6] = 0;
}
static void meta_ecd(const uint8_t *m)
{
    char a[10], b[10]; int z = 1;
    for (int k = 6; k < 12; k++) if (m[k]) z = 0;
    decode_callsign_bytes(a, m); char *o = put(mecd, a);
    if (!z) { decode_callsign_bytes(b, m + 6); *o++ = ' '; o = put(o, b); }
    *o = 0;
}
static void meta_text(const m17rx_event_t *e)
{
    if ((e->lsf_type >> 3 & 3u) != 0u) return;              /* szyfrowanie: META to nie dane jawne */
    if ((e->lsf_type >> 5 & 3u) == 1u) { meta_pos(e->meta); return; }
    if ((e->lsf_type >> 5 & 3u) == 2u) { meta_ecd(e->meta); return; }
    if ((e->lsf_type >> 5 & 3u) != 0u) return;              /* podtyp 3 -- zarezerwowany */
    uint8_t c = e->meta[0], b = c & 15u; int i = 0;
    if (!c) { for (int k = 1; k < 14; k++) b |= e->meta[k]; if (!b) return; b = 1u; c = 0x11u; }   /* bez bajtu sterujacego */
    while (i < 3 && !(b >> i & 1u)) i++;
    if (b != (1u << i)) return;
    for (int k = 0; k < 13; k++) { char ch = (char)e->meta[1 + k]; mtxt[i * 13 + k] = ch >= ' ' && ch < 127 ? ch : ' '; }
    mt_have |= b; mt_need = (uint8_t)(c >> 4 ? c >> 4 : 1u);
}
static int meta_ok(void) { return mt_need && (mt_have & mt_need) == mt_need; }
static void on_event(void *u, const m17rx_event_t *e)
{
    (void)u;
    switch (e->type) {
    case M17RX_EV_LSF: case M17RX_EV_LSF_LICH:
        fn_session(e->pos);
        if (e->type == M17RX_EV_LSF) dec_pend = 1;   /* #351: znacznik dostanie 1. ramka tej sesji przyjeta do kolejki */
        cap_lsf();
        if (!same(cur.src, e->src)) { mt_have = mt_need = 0; mpos[0] = mecd[0] = 0; for (int k = 0; k < 52; k++) mtxt[k] = ' '; }
        meta_text(e);
        cpy(cur.src, e->src, 10); cpy(cur.dst, e->dst, 10);
        cur.frames = 0; cur.good = cur.mut = 0; cur.via_lich = (e->type == M17RX_EV_LSF_LICH);
        lsf_total++;
        heard_add(e->src, e->dst);
        {   /* G-2: do historii -- poczatek tekstu META albo lokator / rozszerzony znak */
            char *h = heard[0].txt; int n = 0;
            if (meta_ok()) { while (n < 16) { h[n] = mtxt[n]; n++; } while (n > 0 && h[n - 1] == ' ') n--; }
            else if (mpos[0] || mecd[0]) { const char *p = mpos[0] ? mpos : mecd; while (n < 16 && p[n]) { h[n] = p[n]; n++; } }
            if (n) h[n] = 0;
        }
        break;
    case M17RX_EV_STREAM:
        if (!fn_accept(e)) break;
        cur.frames++; frames_total++; last_fn = e->fn;

        if (e->errs <= M17_MUTE_ERRS) cur.good++;
        if (e->errs > M17_MUTE_ERRS) { v_mute++; cur.mut++; }
        else if (voice_ok) {
            if (pq_w - pq_r < PQ) { pq[pq_w & (PQ - 1u)].fn = (uint16_t)e->fn; for (int i = 0; i < 16; i++) pq[pq_w & (PQ - 1u)].d[i] = e->data[i]; pq[pq_w & (PQ - 1u)].rs = dec_pend; dec_pend = 0; pq_w++; }
            else v_drop++;
        }
        cur.last_tick = ticks;
        if (heard[0].call[0]) { heard[0].frames++; heard[0].sec = now_sec(); }
        break;
    case M17RX_EV_LOST:
        fn_reset();
        break;
    }
    sig++;
}

/* Wlasna kolejka dzwieku 2 s: gospodarz trzyma tylko 0,5 s, a pierwsze dostrojenie do nadania
   liczy sie w radiu dluzej. Odbiornik w trakcie liczenia wola drain() (m17rx_t.poll). */
#define FQ 16384u
static int16_t *fq;
static uint32_t fq_w, fq_r;

#ifndef M17APP_FORCE_BACK
#define M17APP_FORCE_BACK 0u
#endif
uint32_t m17app_backlog2(void) { return fq_w - fq_r + M17APP_FORCE_BACK; }

#ifndef M17APP_CAP
#define M17APP_CAP 32768u
#endif
#define CAP ((uint32_t)M17APP_CAP)   /* 13.12: sonda SLOTY2 z mniejszym przechwytem (CAPerr100 przy 64 KB) */
#define CAP_AFTER (CAP == 32768u ? 24000u : CAP * 3u / 4u)   /* domyslnie jak dotad 24000; 8192 -> 6144 (0,77 s po, 0,25 s przed) */
#define CAP_CHUNK 720u
static int16_t *cap;
static uint32_t cap_n, cap_stop, cap_pos, cap_frozen_at;
static int cap_state;                           /* 0 czeka na LSF, 1 nagrywa po LSF, 2 zapis, 3 gotowe, <0 blad */
static char cap_line[1024];

static char cap_why; static uint32_t cap_t0, cap_t1, cap_ms, cap_off, cap_n0, cap_txn; static int cap_hdr;
static uint32_t lv_show, tx_n;                   /* (definicje nizej) */
static uint32_t clk_now(void) { return H->abi >= 13u && H->clk8k ? *H->clk8k : 0u; }
static void cap_put(int16_t v)
{
    if (!cap || cap_state >= 2) return;
    cap[cap_n++ & (CAP - 1u)] = v;
    if (cap_state == 1 && cap_n == cap_stop) { cap_state = 2; cap_frozen_at = cap_n; cap_pos = 0; cap_hdr = 0; cap_t1 = clk_now(); }
}
static void cap_trig(char why)
{
    if (!cap || !(cap_state == 0 || cap_state == 3)) return;
    if (why == 'L' && cap_state != 0) return;            /* LSF tylko pierwszy raz */
    cap_state = 1; cap_stop = cap_n + CAP_AFTER; cap_why = why; cap_t0 = clk_now();
    cap_off = H->abi >= 15u ? HW->rec_off & 7u : 0u;
    cap_n0 = cap_n; cap_txn = CAP_AFTER;                /* recenzja 7632283992: tx= probki z czasu PTT (CAP_AFTER = PTT dluzsze niz okno) */
}
static void cap_lsf(void) { cap_trig('L'); }
static char b64(uint32_t v) { v &= 63u; return (char)(v < 26 ? 'A' + v : v < 52 ? 'a' + v - 26 : v < 62 ? '0' + v - 52 : v == 62 ? '+' : '/'); }
static void cap_step(void)
{
    if (cap_state != 2) return;
    int ls = H->log_state();
    if (ls == 1) return;                         /* poprzedni wiersz jeszcze sie zapisuje */
    if (ls < 0 && cap_pos) { cap_state = ls; return; }
    if (cap_pos >= CAP * 2u) { cap_state = 3; return; }
    if (!cap_hdr) {
        char *h = cap_line;
        cap_ms = (cap_t1 - cap_t0) / 8u;
        h = put(h, "M17CAPI w="); *h++ = cap_why; h = put(h, " ptt="); h = num(h, tx_n); h = put(h, " ms="); h = num(h, cap_ms);
        h = put(h, " lv="); h = num(h, lv_show); h = put(h, " off="); h = num(h, cap_off);
        h = put(h, " tx="); h = num(h, cap_txn);
        *h++ = '\n';
        if (H->log_write(cap_line, (uint32_t)(h - cap_line)) == 0) cap_hdr = 1;
        return;
    }
    const uint8_t *src = (const uint8_t *)cap;
    uint32_t base = (cap_frozen_at & (CAP - 1u)) * 2u;   /* najstarsza probka */
    char *o = cap_line;
    o = put(o, "M17CAP "); uint32_t q = cap_pos / CAP_CHUNK;
    *o++ = (char)('0' + q / 100u % 10u); *o++ = (char)('0' + q / 10u % 10u); *o++ = (char)('0' + q % 10u); *o++ = ' ';
    uint32_t n = CAP * 2u - cap_pos < CAP_CHUNK ? CAP * 2u - cap_pos : CAP_CHUNK;
    for (uint32_t i = 0; i < n; i += 3u) {
        uint32_t v = 0;
        for (uint32_t j = 0; j < 3u; j++) v = (v << 8) | (i + j < n ? src[(base + cap_pos + i + j) % (CAP * 2u)] : 0u);
        *o++ = b64(v >> 18); *o++ = b64(v >> 12); *o++ = i + 1u < n ? b64(v >> 6) : '='; *o++ = i + 2u < n ? b64(v) : '=';
    }
    *o++ = '\n';
    if (H->log_write(cap_line, (uint32_t)(o - cap_line)) == 0) cap_pos += n;
}

static void drop_watch(void);
/* --- sonda poziomu (M17 TX, krok 2: skad dzwiek mikrofonu) ---
 * Co 1 s: najwiekszy RMS z okien 0,25 s na wejsciu (kanal 0) -- w szczegolach (wiersz 2, "lv").  Do tego reczny
 * przechwyt (szczegoly, srodek okna): 1 s przed + 3 s po dotknieciu do FT8LOG.ADI -- pytanie: czy w czasie PTT
 * (albo VOICE TX RECORD) kanal 0 niesie mikrofon.  Bez adresow radia.  Nic nie klucze. */
static uint32_t lv_show;                                        /* ostatni RMS sekundy (szczegoly, wiersz 2) */
static uint32_t lv_n, lv_pk, lv_rms, lv_pk1, lv_w;
static uint64_t lv_ss;
static uint32_t isqrt(uint64_t v) { uint64_t r = 0, b = (uint64_t)1 << 62; while (b > v) b >>= 2; while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; } return (uint32_t)r; }
static void lv_put(int16_t v)
{
    uint32_t a = (uint32_t)(v < 0 ? -(int32_t)v : v);
    lv_ss += (uint64_t)a * a; if (a > lv_pk1) lv_pk1 = a;
    if (++lv_n < 2000u) return;
    uint32_t r = isqrt(lv_ss / lv_n); lv_n = 0; lv_ss = 0;
    if (r > lv_rms) lv_rms = r;
    if (lv_pk1 > lv_pk) lv_pk = lv_pk1;
    lv_pk1 = 0;
    if (++lv_w >= 4u) { lv_w = 0; lv_show = lv_rms; lv_rms = 0; lv_pk = 0; sig++; }   /* sekunda gotowa */
}
static int tx_on;
#define MICQ 2048u                                      /* 256 ms mikrofonu (8 kHz) */
static int16_t *micq;                                   /* 26.12: w obszarze aux (szczyt RAM) -- 4 KB areny wolne na kod */
static uint32_t mic_w, mic_r, mic_n, mic_e;             /* mic_n: probki od startu PTT lub odrzucenia kolejki, mic_e: suma |probka| */
#define MC_PUT(v) do { } while (0)
static void mic_put(int16_t v) { MC_PUT(v);
    if (mic_w - mic_r >= MICQ) mic_r++; micq[mic_w++ & (MICQ - 1u)] = v; mic_n++; mic_e += (uint32_t)(v < 0 ? -v : v); }
/* #251 A: potwierdzona nieciaglosc bez dopelnienia cisza (pominiecie hosta w Direct; w S2MIC przez s2_discard z #381) --
   odrzuc nieskonsumowane probki sprzed luki, by zadna para 40 ms nie laczyla starej i nowej strony; para powstanie
   dopiero po zebraniu 320 swiezych probek (brama konsumenta mic_w - mic_r >= M17C2_SAMPLES). Sciezka bez luki bez zmian. */
static void mic_discontinuity(void) { mic_r = mic_w; }

#define S2_RING_ADDR 0x204016E4u
#define S2_W_ADDR 0x20401924u
#define S2R ((const volatile int16_t *)S2_RING_ADDR)
#define S2W (*(const volatile uint8_t *)S2_W_ADDR)
static uint32_t s2_rd = 0xFFu;
static int32_t s2_x, s2_y, s2_env;
/* 25.12: maksymalne wzmocnienie AGC (domyslnie 16 jak dotad); wariant na cichy surowy mikrofon: -D M17APP_S2GMAX=64 */
#define S2_EF (8000 / M17APP_S2GMAX)                      /* obwiednia, ponizej ktorej wzmocnienie = maks. (16 -> 500) */

static const int16_t s2_h[21] = {   /* projekt 48 odczepow; skrajne 3 z kazdej strony (0, -1, -2 / 32768, < -80 dB) pominiete -> 42 */
    -2, 4, 17, 38, 63,
    78, 68, 14, -93, -246, -413, -536, -540,
    -349, 92, 792, 1701, 2715, 3681, 4442, 4858
};
static int16_t s2_fx[42];                                 /* liniowo: [0] najstarsza, [41] najnowsza */
static void __attribute__((noinline)) s2fir_reset(void) /* linia FIR od zera (razem z HPF/AGC) */
{
    _Pragma("clang loop unroll(disable) vectorize(disable)") for (uint32_t i = 0; i < 42u; i++) s2_fx[i] = 0;
}
#define S2FIR_RESET() s2fir_reset()
/* 6 probek 48 kHz (z pierscienia) -> 1 probka 8 kHz */
static int32_t __attribute__((noinline)) s2_fir6(const int16_t *x)
{
    _Pragma("clang loop unroll(disable) vectorize(disable)") for (uint32_t i = 0; i < 36u; i++) s2_fx[i] = s2_fx[i + 6u];
    _Pragma("clang loop unroll(disable) vectorize(disable)") for (uint32_t i = 0; i < 6u; i++) s2_fx[36u + i] = x[i];
    int32_t acc = 16384;
    _Pragma("clang loop unroll(disable) vectorize(disable)") for (uint32_t k = 0; k < 21u; k++) acc += (int32_t)s2_h[k] * ((int32_t)s2_fx[k] + s2_fx[41u - k]);
    return acc >> 15;
}
static uint32_t s2_prev, s2_still;
uint32_t s2_turns, s2_ndisc;                            /* P0 22.12: zgubione obroty pierscienia / odrzucenia kolejki (licznik do proby) */
static void s2_discard(void)
{
    s2_ndisc++;
    mic_discontinuity();                                 /* #251 A: odrzuc czesciowa pare (wspolne z Direct) */
    mic_n = mic_e = 0;
    s2_x = s2_y = s2_env = 0;
    S2FIR_RESET();
}
static uint32_t clk8(void);
static void mic_put(int16_t v);
static void s2mic_tick(void)
{
    uint32_t w = S2W & 7u, now = clk8();
    if (s2_rd > 7u || !tx_on) { s2_rd = w; s2_prev = now; s2_still = 0; return; }
    /* One ring turn is 48 samples at 8 kHz. Compare adjacent reads only.
       Assumes a running clk8 and <=10 samples of relative phase error
       (two independent six-sample grids). Frozen clocks can hide a turn. */
    {
        uint32_t dt = now - s2_prev;
        uint32_t visible = ((w - s2_rd) & 7u) * 6u;
        s2_prev = now;
        /* A quantised clock can stay constant across one block.
           Count visible progress even across polls with no new PCM.
           After two blocks, discard pending PCM and wait for clock
           progress. An unobserved whole turn remains ambiguous. */
        if (!dt) {
            if (s2_still < 12u) s2_still += visible;
            if (s2_still >= 12u) {
                s2_discard();
                s2_rd = w;
                return;
            }
        } else {
            uint32_t stalled = s2_still >= 12u;
            s2_still = 0;
            if (stalled || dt >= 0x80000000u || (dt < visible && visible - dt > 10u)) {
                s2_discard();
                s2_rd = w;
                return;
            }
        }
        if (dt >= visible + 38u) {
            uint32_t delta = dt - visible;
            /* Never fill more than the queue can hold. Re-anchor after
               a long stall or backward clock jump, discard stale PCM. */
            if (dt > MICQ + 10u) {   /* skrot: rownowazny ponizszemu (poza tolerancja albo gap + visible > MICQ -> s2_discard) */
                s2_discard();
            } else {
                uint32_t gap = ((delta + 24u) / 48u) * 48u;
                if (delta + 10u >= gap && delta <= gap + 10u) {
                    s2_turns += gap / 48u;
                    s2_x = s2_y = s2_env = 0;
                    S2FIR_RESET();
                    if (gap + visible > MICQ) s2_discard();
                    else for (uint32_t k = 0; k < gap; ++k) mic_put(0);
                } else s2_discard();   /* poza +-10 od pelnego obrotu: zalozenie zegara naruszone -- odrzuc, nie sklejaj (#251 A, recenzja 7943036559) */
            }
        }
    }
    uint32_t last_move = 0, wrapped = 0;
    while (s2_rd != w) {
        /* Finish volatile reads before touching the filter or the queue.
           The writer may already be filling the slot at its current cursor.
           A hidden whole turn with a stalled clock remains ambiguous. */
        int16_t blk[36];                                  /* caly blok skopiowany PRZED sprawdzeniem (jak sumy) */
        _Pragma("clang loop unroll(disable) vectorize(disable)") for (uint32_t i = 0; i < 36u; i++) blk[i] = S2R[s2_rd * 36u + i];
        uint32_t moved = (S2W - w) & 7u;
        uint32_t age = clk8() - now;
        if (moved < last_move) wrapped = 1;
        last_move = moved;
        if (wrapped || moved >= ((s2_rd - w) & 7u) || age >= 38u) {
            s2_x = s2_y = s2_env = 0;
            S2FIR_RESET();
            for (uint32_t k = 0; k < 6u; k++) mic_put(0);
            s2_rd = (s2_rd + 1u) & 7u;
            continue;
        }
        for (uint32_t i = 0; i < 6u; i++) {
            int32_t a = s2_fir6(&blk[i * 6u]);

            s2_y = (s2_y + a - s2_x) * 120 / 128; s2_x = a;
            {
                int32_t m = s2_y < 0 ? -s2_y : s2_y;
                if (m > s2_env) s2_env = m;
                /* A right shift alone freezes the gain below 2048.
                 * Keep the original decay above that range and stop at unity
                 * step size until the maximum gain threshold (500). */
                else if (s2_env >= 2048) s2_env -= s2_env >> 11;
                else if (s2_env > S2_EF && s2_env > m) --s2_env;
                int32_t g = M17APP_S2TGT * 16 / (s2_env > S2_EF ? s2_env : S2_EF);   /* w 1/16 */
                if (g > 16 * M17APP_S2GMAX) g = 16 * M17APP_S2GMAX;

                if (g < 2) g = 2;
                int32_t v = s2_y * g / 16;
                mic_put((int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v));
            }
        }
        s2_rd = (s2_rd + 1u) & 7u;
    }
}
static void drain(void *u)
{
    int16_t b[48];
    (void)u;
    for (;;) {
        uint32_t p0 = apos, n = H->audio_read(&apos, b, 48);
        if (apos - p0 > n && ticks > 64) hlost += apos - p0 - n;  /* gospodarz pominal */
        if (!n) break;
        for (uint32_t i = 0; i < n; i++) {
            cap_put(b[i]);
            lv_put(b[i]);
            if (tx_on) continue;
            if (fq_w - fq_r >= FQ) { fq_r++; if (ticks > 64) hlost++; }   /* nasza kolejka pelna */
            fq[fq_w++ & (FQ - 1)] = b[i];
        }
    }
    drop_watch();
}

static uint32_t n_sleep, n_sleep_b, n_poll, n_push, n_p12;

#define YIELD 16u
#ifndef LEAN_HI
#define LEAN_HI 640u
#endif
#define BACK_HI 640u                                   /* zaleglosc > 80 ms (2 ramki): tryb nadrabiania */
#ifndef SKIP_HI
#define SKIP_HI 4000u
#endif
static uint32_t v_skip, n_skip;                        /* ms przeskoczone, ile razy */
#define DWIN 2000u
static uint32_t y_clk, gap_max, gap_pc, gap_pc0, last_pc, w_gap, w_pc, w_pc0, d_win0, d_min, d_prev, d_have, dr_n, dr_max, dr_tot;
static struct { uint32_t t, lost, gap, pc, pc0; } dre[16];
static uint32_t dre_w, dre_r, p_lost, p_t, p_gap, p_pc, p_pc0;
static uint32_t clk8(void) { return H->abi >= 13u && H->clk8k ? *H->clk8k : 0u; }
static void gap_mark(uint32_t pc)
{
    uint32_t g = clk8() - y_clk;
    if (g > gap_max) { gap_max = g; gap_pc = pc; gap_pc0 = last_pc;
    }
    if (g > w_gap) { w_gap = g; w_pc = pc; w_pc0 = last_pc; }
    last_pc = pc;
}
static void drop_watch(void)
{
    if (H->abi < 13u || !H->clk8k) return;
    uint32_t t = clk8(), d = t - apos;
    if (!d_have) { d_have = 1; d_win0 = t; d_min = d_prev = d; return; }
    if ((int32_t)(d - d_min) < 0) d_min = d;
    if (t - d_win0 < DWIN) return;
    /* brak rozciagniety na dwa okna = jedno zdarzenie: przyrost sumowany, zamkniety w pierwszym oknie bez przyrostu */
    uint32_t l = d_have == 2 && (int32_t)(d_min - d_prev) >= 24 ? d_min - d_prev : 0u;
    if (l) {
        if (!p_lost) { p_t = t; p_gap = w_gap; p_pc = w_pc; p_pc0 = w_pc0; }
        else if (w_gap > p_gap) { p_gap = w_gap; p_pc = w_pc; p_pc0 = w_pc0; }
        p_lost += l;
    } else if (p_lost) {
        dr_n++; dr_tot += p_lost; if (p_lost > dr_max) dr_max = p_lost;
        if (dre_w - dre_r < 16u) { uint32_t i = dre_w++ & 15u; dre[i].t = p_t; dre[i].lost = p_lost; dre[i].gap = p_gap; dre[i].pc = p_pc; dre[i].pc0 = p_pc0; }
        p_lost = 0; sig++;
    }
    d_have = 2; d_prev = d_min; d_min = d; d_win0 = t; w_gap = 0;
}
static char *hex8(char *o, uint32_t v) { for (int i = 28; i >= 0; i -= 4) *o++ = "0123456789abcdef"[(v >> i) & 15u]; return o; }
static void gap_log_step(void)                  /* po przechwycie: jedno zdarzenie braku na przebieg, gdy dziennik wolny */
{
    dre_r = dre_w; return;
    if (dre_r == dre_w || cap_state == 1 || cap_state == 2 || !H->log_write) return;
    if (H->log_state() == 1) return;
    uint32_t i = dre_r & 15u; char *o = cap_line;
    o = put(o, "M17GAP t"); o = num(o, dre[i].t / 8u); o = put(o, "ms lost"); o = num(o, dre[i].lost * 10u / 8u);
    o = put(o, "e-1ms gap"); o = num(o, dre[i].gap * 10u / 8u); o = put(o, "e-1ms pc"); o = hex8(o, dre[i].pc);
    o = put(o, " pc0 "); o = hex8(o, dre[i].pc0); o = put(o, " app "); o = hex8(o, (uint32_t)(uintptr_t)&gap_log_step);
    *o++ = '\n';
    if (H->log_write(cap_line, (uint32_t)(o - cap_line)) == 0) dre_r++;
}
static void calc_poll(void *u)
{
    drain(u);
    if (tx_on) s2mic_tick();
    if (H->abi >= 13u && H->clk8k) {
        gap_mark((uint32_t)(uintptr_t)__builtin_return_address(0));

        uint32_t behind = m17app_backlog2() > BACK_HI;
        if (clk8() - y_clk >= (behind ? YIELD : YIELD / 2u) && H->sleep_ms) {
            H->sleep_ms(behind ? 1u : 2u); n_sleep++; if (behind) n_sleep_b++; y_clk = clk8(); drain(u);
            if (tx_on) s2mic_tick();   /* po spaniu tez (sen przy zajetym radiu moze trwac dluzej niz 2 ms) */
        }
    } else if (H->abi >= 12u && H->sleep_ms && ++n_p12 >= 6u) { n_p12 = 0; H->sleep_ms(1); n_sleep++; drain(u); }   /* ABI 12: co 6. poll (gesto rozstawione) */
    keep_quiet();
    if ((++n_poll & 255u) == 0) sig++;                     /* okno odswieza sie tez w czasie dlugiego liczenia */
}

#define TXB 8192u                                       /* pierscien 48 kHz: 170 ms */
#define TX_AHEAD 4800u                                  /* wyprzedzenie 100 ms */

#define M17TX_PEQ_ONLY M17APP_PEQ                       /* tylko wybrana tablica w M17.BIN (miejsce w arenie) */
#include "m17tx_peq.h"
static const uint8_t lvl_tab[5] = { 70, 85, 100, 120, 140 };
static uint8_t set_lvl = 2;                             /* poziom stosowany tylko z PEQ 122 (build radia); PEQ 0 = tor plaski na PC */

#define TX_SHAPE(o) m17tx_shape36_peqi(&txsh, txq, o, M17TX_PEQ220_AMP * lvl_tab[set_lvl % 5u] / 100, m17tx_peq220, M17TX_PEQ220_W, M17TX_PEQ220_P)
#ifndef M17TX_AMP
#define M17TX_AMP 2000
#endif
#define TX_CAN 10
static int16_t *txb;
static m17tx_ring_t *txq;
static m17tx_t txt;
static m17tx_shaper_t txsh;
static uint32_t tx_sess_my, tx_live_last, tx_quiet, tx_t0, tx_fr, tx_n;
static int tx_err, tx_mic;                              /* tx_mic: 0 czeka, 1 mikrofon, -1 pikniecia */

static uint8_t set_eot = M17APP_EOT, tx_tq;

static uint8_t set_dg = 1u;

#define NSETF 6                                        /* GUI G-1: +TX MSG */
static uint8_t set_to, set_mod, set_can = 10, set_f, set_dirty, set_gps;       /* set_to: 0 @ALL, 1 ECHO, 2 reflektor */
static int8_t set_ld;                                   /* 0 nic, 1 czytaj, 2 czeka na kawalek, 3 gotowe, < 0 blad */
static char set_ln[128]; static uint8_t set_ll;
static char set_dst[10];
static const char *const set_tn[4] = { "@ALL", "ECHO", "M17-M17", "" };

static char set_call[10], set_edb[53]; static uint8_t set_edw, set_tprev;   /* set_edw: 1 = klawiatura TO, 2 = TX MSG */

static char set_msg[53];
static const char *set_tname(void) { return set_to == 3u ? (set_call[0] ? set_call : "CALL...") : set_tn[set_to < 3u ? set_to : 0u]; }
static void set_ed_open(void)
{
    if (H->abi < 17u || !H->edit_text) return;
    if (H->edit_text("To call", set_edb, 9u) == 0) set_edw = 1;
}
static void set_msg_open(void)
{
    if (H->abi < 17u || !H->edit_text || set_edw) return;
    if (H->edit_text("TX MSG", set_edb, 52u) == 0) set_edw = 2;
}
static void set_ed_poll(void)                           /* z tick: wynik klawiatury */
{
    if (!set_edw || H->ed_res == 0) return;
    if (set_edw == 2) {                                 /* G-1: TX MSG -- znaki drukowalne ASCII, bez spacji z prawej */
        set_edw = 0;
        if (H->ed_res == 1) {
            int k = 0;
            for (int i = 0; i < 52 && set_edb[i]; i++) { char c = set_edb[i]; set_msg[k++] = c >= ' ' && c < 127 ? c : ' '; }
            while (k > 0 && set_msg[k - 1] == ' ') k--;
            set_msg[k] = 0; set_dirty = 1;
        }
        sig++; return;
    }
    set_edw = 0;
    if (H->ed_res == 1) {
        int k = 0, ok = 1;
        for (int i = 0; i < 9 && set_edb[i]; i++) {
            char c = set_edb[i];
            if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if (c == ' ' && k == 0) continue;
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '/' || c == '.' || c == ' ')) ok = 0;
            set_call[k++] = c;
        }
        while (k > 0 && set_call[k - 1] == ' ') k--;
        set_call[k] = 0;
        if (k < 3 || !ok) set_call[0] = 0;              /* zly znak: nic */
        else { set_to = 3u; set_dirty = 1; }            /* zapis od razu (strona moze byc zamknieta) */
    }
    if (set_to == 3u && !set_call[0]) set_to = set_tprev < 3u ? set_tprev : 0u;   /* porzucone: poprzedni cel */
    sig++;
}
static const char *set_dst_get(void)
{
    const char *t = set_tname(); int n = 0;
    for (; t[n]; n++) set_dst[n] = t[n];
    if (set_to == 2u) { set_dst[n++] = ' '; set_dst[n++] = (char)('A' + set_mod % 26u); }
    set_dst[n] = 0; return set_dst;
}

static uint8_t gps_meta[14];
static uint32_t gps_t;
#define GPS_NOINL __attribute__((noinline))
GPS_NOINL static uint32_t dig(const char *p, int n) { uint32_t v = 0; for (int i = 0; i < n; i++) v = v * 10u + (p[i] >= '0' && p[i] <= '9' ? (uint32_t)(p[i] - '0') : 0u); return v; }
GPS_NOINL static void put24(uint8_t *b, int32_t v) { b[0] = (uint8_t)(v >> 16); b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)v; }
GPS_NOINL static int gps_parse(const char *s, int n, uint8_t *m)
{
    for (int i = 0; i + 18 <= n; i++) {
        const char *a = s + i, *b = a + 9;
        if (a[4] != '.' || (a[7] != 'N' && a[7] != 'S') || b[5] != '.' || (b[8] != 'E' && b[8] != 'W')) continue;
        uint32_t la = dig(a, 2) * 6000u + dig(a + 2, 2) * 100u + dig(a + 5, 2), lo = dig(b, 3) * 6000u + dig(b + 3, 2) * 100u + dig(b + 6, 2);
        if (la > 540000u || lo > 1080000u) return 0;
        int32_t ra = (int32_t)(la * 15u + la * 5344u / 10000u + la * 574u / 10000000u), rb = (int32_t)(lo * 7u + lo * 767u / 1000u + lo * 2287u / 10000000u);
        for (int k = 0; k < 14; k++) m[k] = 0;
        m[0] = 0x02u;                                       /* typ stacji: reczna */
        m[1] = 0x80u;                                       /* wazne tylko lat/lon */
        put24(m + 3, a[7] == 'S' ? -ra : ra); put24(m + 6, b[8] == 'W' ? -rb : rb);
        return 1;
    }
    return 0;
}
GPS_NOINL static void gps_step(void)
{
    return;
    if (!set_gps || tx_on || H->abi < 8u || !H->position || ticks - gps_t < 14000u) return;
    gps_t = ticks;
    char p[100]; int n = H->position(p, (int)sizeof p - 1);
    if (n <= 0 || !gps_parse(p, n, gps_meta)) gps_meta[1] = 0;
    sig++;
}
static uint32_t set_kv(const char *l, const char *k, uint32_t def, uint32_t max)
{
    for (; *l; l++) {
        const char *a = l, *b = k;
        while (*b && *a == *b) { a++; b++; }
        if (!*b) { uint32_t v = 0; int d = 0; while (*a >= '0' && *a <= '9') { v = v * 10u + (uint32_t)(*a++ - '0'); d = 1; } return d && v <= max ? v : def; }
    }
    return def;
}
static void set_line(void)                              /* jeden wiersz pliku: "M17SET to=2 mod=3 can=10 eot=1" */
{
    set_ln[set_ll] = 0; set_ll = 0;
    const char *p = "M17SET "; for (int i = 0; p[i]; i++) if (set_ln[i] != p[i]) return;
    set_msg[0] = 0;
    for (char *l = set_ln; *l; l++)                     /* G-1: " msg=" zawsze ostatnie -- tekst do konca wiersza */
        if (l[0] == ' ' && l[1] == 'm' && l[2] == 's' && l[3] == 'g' && l[4] == '=') {
            int k = 0; for (char *p = l + 5; *p && k < 52; p++) set_msg[k++] = *p;
            while (k > 0 && set_msg[k - 1] == ' ') k--;
            set_msg[k] = 0; *l = 0; break; }           /* reszta wiersza (klucze) bez tekstu wiadomosci */
    set_to = (uint8_t)set_kv(set_ln, "to=", set_to, 3u);
    for (const char *l = set_ln; *l; l++)
        if (l[0] == 'c' && l[1] == 'a' && l[2] == 'l' && l[3] == 'l' && l[4] == '=') {
            int k = 0; for (l += 5; *l && *l != ' ' && k < 9; l++) set_call[k++] = *l;
            set_call[k] = 0; break; }
    if (set_to == 3u && !set_call[0]) set_to = 0u; set_mod = (uint8_t)set_kv(set_ln, "mod=", set_mod, 25u);
    set_can = (uint8_t)set_kv(set_ln, "can=", set_can, 15u);
    set_gps = (uint8_t)set_kv(set_ln, "gps=", set_gps, 1u);
    set_lvl = (uint8_t)set_kv(set_ln, "lvl=", set_lvl, 4u);
}
#define set_buf cap_line                                 /* wspolny z przechwytem: dziennik i tak pisze jedno na raz */
#define SET_CH 512u
static int set_work(void)                               /* 1 = dziennik zajety przez ustawienia (inni nie pisza) */
{
    if (!H->log_write || H->abi < 6u || !H->log_read) return 0;
    int st = H->log_state();
    if (st == 1) return set_ld == 2 || set_dirty == 2;
    if (set_ld == 1) { if (H->log_read(set_buf, SET_CH) == 0) set_ld = 2; return 1; }
    if (set_ld == 2) {

        if (st < 0) { if (st == -6 && set_ll) { set_line(); sig++; } set_ld = st == -6 ? 3 : (int8_t)st; return 0; }   /* -6: pliku jeszcze nie ma -- domyslne */
        for (uint32_t i = 0; i < H->log_got; i++) {
            char c = set_buf[i];
            if (c == '\n' || c == '\r') { if (set_ll) set_line(); }
            else if (set_ll < sizeof set_ln - 1u) set_ln[set_ll++] = c;
        }
        if (H->log_got < SET_CH) { if (set_ll) set_line(); set_ld = 3; sig++; return 0; }
        if (H->log_read(set_buf, SET_CH) != 0) set_ld = -1;
        return 1;
    }
    if (set_dirty == 1 && (set_ld >= 3 || set_ld < 0)) {
        char *o = set_buf;
        o = put(o, "M17SET to="); o = num(o, set_to); o = put(o, " mod="); o = num(o, set_mod);
        o = put(o, " can="); o = num(o, set_can); o = put(o, " eot="); o = num(o, set_eot); o = put(o, " gps="); o = num(o, set_gps);
        if (set_call[0]) { o = put(o, " call="); o = put(o, set_call); }
        o = put(o, " lvl="); o = num(o, set_lvl);
        if (set_msg[0]) { o = put(o, " msg="); o = put(o, set_msg); }   /* G-1: zawsze ostatnie */
        *o++ = '\r'; *o++ = '\n';
        if (H->log_write(set_buf, (uint32_t)(o - set_buf)) == 0) set_dirty = 2;
        return 1;
    }
    if (set_dirty == 2) set_dirty = 0;
    return 0;
}
static char tx_call[10];
static void tx_call_get(void)
{
    const char *m = H->mycall ? H->mycall() : 0; int n = 0;
    if (m) for (; n < 8 && m[n] && m[n] != ' '; n++) tx_call[n] = m[n];
    tx_call[n] = 0;
}

static uint32_t md_mask;
static void md_step(void) { if (HW && H->abi >= 15u) md_mask |= 1u << ((HW->rec_off >> 8) & 15u); }

static uint8_t tx_mm[14], tx_msub;
static void tx_meta(uint32_t sf)
{
    int gps = set_gps && gps_meta[1], n = 0;
    while (n < 52 && set_msg[n]) n++;
    uint32_t nb = (uint32_t)(n + 12) / 13u;
    for (int i = 0; i < 14; i++) tx_mm[i] = 0;
    tx_msub = 0;
    if (gps && (!nb || !(sf & 1u))) { for (int i = 0; i < 14; i++) tx_mm[i] = gps_meta[i]; tx_msub = 1; return; }
    if (!nb) return;
    uint32_t b = (gps ? sf >> 1 : sf) % nb;
    tx_mm[0] = (uint8_t)((((1u << nb) - 1u) << 4) | (1u << b));
    for (uint32_t k = 0; k < 13u; k++) { uint32_t j = b * 13u + k; tx_mm[1 + k] = (uint8_t)((int)j < n ? set_msg[j] : ' '); }
}
static void tx_meta_sf(void)                            /* przed m17tx_voice: nowa superramka -> nowe META */
{
    if (txt.lich || !tx_fr) return;
    tx_meta(tx_fr / 6u);
    m17tx_set_meta(&txt, tx_msub, tx_mm);
}
static char *md_txt(char *o)
{
    if (!md_mask) *o++ = '-';
    for (uint32_t k = 0; k < 16u; k++) if (md_mask >> k & 1u) *o++ = (char)(k < 10u ? '0' + k : 'A' + k - 10u);
    return o;
}
static void tx_step(void)
{
    md_step();
    if (!txb || !txq) return;
    uint32_t sess = H->tx_sess, live = H->tx_live;
    if (sess != tx_sess_my) {                            /* nowe PTT w torze z sieci */
        tx_sess_my = sess; tx_on = 0; tx_err = 0;
        tx_call_get();
        txq->w = txq->r = 0; m17tx_shaper_init(&txsh); mic_w = mic_r = mic_n = mic_e = 0; tx_mic = 0;
        /* New session: discard old filter history, gain and pending S2 blocks.
           The first tick anchors the reader and clock to this session. */
        s2_x = s2_y = s2_env = 0;
        s2_rd = 0xFFu;
        S2FIR_RESET();                                   /* 25.12: linia FIR tez od zera na nowe PTT */
        if (!tx_call[0]) tx_err = 1;                     /* brak MY Call: nic nie nadajemy (cisza) */
        else if (tx_meta(0u), m17tx_begin_m(&txt, txq, tx_call, set_dst_get(), set_can, tx_msub, tx_mm)) tx_err = 2;
        else {
            tx_on = 1; tx_fr = 0; tx_t0 = live; tx_live_last = live; tx_quiet = 0; tx_n++; tx_tq = 0;
            if (H->abi >= 16u) { if (set_eot) HW->tx_tail |= 1u; else HW->tx_tail &= ~1u; }

            if (H->abi >= 15u) HW->rec_off = (HW->rec_off & ~1u) | ((tx_n & 1u) ? 0u : 1u);
            cap_trig('P');
        }
        sig++;
    }
    if (!tx_on) return;
    if (live != tx_live_last) { tx_live_last = live; tx_quiet = 0; }
    else if (++tx_quiet > 140u) {                         /* ~100 ms bez przerwan w trybie 2: PTT puszczone */
        tx_on = 0; sig++; if (H->abi >= 15u) HW->rec_off &= ~7u;
        if (cap_state == 1 && cap_why == 'P' && cap_n - cap_n0 < cap_txn) cap_txn = cap_n - cap_n0;   /* koniec odcinka TX w przechwycie */
        return;
    }
    if (live - tx_t0 > 1333u * 120u) return;             /* limit 120 s: dalej cisza (gospodarz tez) */
    /* Validate queued PCM before the voice gate and before Codec2 consumes it. */
    s2mic_tick();

    /* dzwiek od radia (takze gdy przyszedl pozniej niz 40 ms); same zera (srednio |x| < 8) to nie dzwiek -- pikniecia.
       Recenzja 7646885679: "TX audio" znaczy tylko "kodujemy PCM, ktory radio podaje w nadawaniu" -- czy to mikrofon,
       rozstrzyga tresc przechwytu (m17_probe_analyze.py), nie ten wskaznik. */
    if (tx_mic <= 0 && mic_w - mic_r >= M17C2_SAMPLES && mic_e > 8u * mic_n) tx_mic = 1;
    if (H->abi >= 16u && (tx_tq || (HW->tx_tail & 2u))) {
        if (!tx_tq) {
            tx_tq = 1; sig++;
            uint32_t r = txq->r, b = r + (M17TX_SYM_PER_FRAME - r % M17TX_SYM_PER_FRAME) % M17TX_SYM_PER_FRAME;
            if ((int32_t)(txq->w - b) > 0) txq->w = b;   /* nieuksztaltowane ramki glosu po biezacej -- odrzucone (limit 250 ms) */
            m17tx_voice(&txt, txq, m17tx_beep[24], 1);   /* ramka EOS (cisza) */
            m17tx_end(&txt, txq);                        /* EOT */
        } else if (tx_tq == 1 && txq->w - txq->r < 8u && HW->tx_w - HW->tx_r < 36u) {
            tx_tq = 2; HW->tx_tail &= ~1u;
        }
    } else
    if (!tx_mic && live - tx_t0 > 53u) tx_mic = -1;      /* ~40 ms bez dzwieku: pikniecia (preambula + LSF = 80 ms zapasu) */
    while (!tx_tq && tx_mic != 0 && txq->w - txq->r < 2u * M17TX_SYM_PER_FRAME) {   /* najwyzej 2 ramki w kolejce: male opoznienie */
        if (tx_mic > 0) {
            static int16_t pcm[M17C2_SAMPLES]; uint8_t pay[16];
            uint32_t k = 0;
            while (k < M17C2_SAMPLES && mic_r != mic_w) pcm[k++] = micq[mic_r++ & (MICQ - 1u)];
            while (k < M17C2_SAMPLES) pcm[k++] = 0;      /* za malo -- dopelnienie cisza */
            m17c2_encode(pcm, pay);
            s2mic_tick();                                /* #388: czytaj slot 2 po koderze, przed skladaniem ramki (~12 ms luki/ramke) */
            tx_meta_sf();
            m17tx_voice(&txt, txq, pay, 0);
        } else { tx_meta_sf(); m17tx_voice(&txt, txq, m17tx_beep[tx_fr % 25u], 0); }
        s2mic_tick();                                    /* #388: i po skladaniu ramki -- tor m17tx nie wolal pollingu */
        tx_fr++;
    }
    uint32_t w = HW->tx_w;
    /* #343: nowe PTT moglo zaczac sie w trakcie kodowania (oddanie procesora z calc_poll) -- gospodarz ustawil wtedy
       tx_r = tx_w, a bloki starej sesji z txq trafilyby na poczatek nowej (model #343: 4788 probek, ~100 ms).  Sesje
       sprawdzamy przed kazdym blokiem; zostaje okno miedzy sprawdzeniem a zapisem tx_w: najwyzej 1 blok (36 probek). */
    while (H->tx_sess == tx_sess_my && w - HW->tx_r + 36u <= TX_AHEAD && txq->w - txq->r >= 8u) {   /* nie wyprzedzaj symboli (cisza w srodku) */
        int16_t o[36];
        TX_SHAPE(o);
        for (int i = 0; i < 36; i++) txb[(w + (uint32_t)i) & (TXB - 1u)] = (set_dg & 2u) ? 0 : o[i];
        w += 36u; HW->tx_w = w;
        s2mic_tick();                                    /* #388: czytaj slot 2 takze w petli ksztaltowania (do 250 ms symboli) */
    }
}
static void c2_poll(void) { calc_poll(0); }          /* na stosie dekodera; calc_poll spi tylko co 2 ms (zegar) */

static void a_stop(void);

#define HYB_ADDR ((volatile uint8_t *)0x202E0534u)
static uint8_t hyb_set;

#define MP_OLD 0xE3C20001u
#define MP_NEW 0xE3820801u
#define MP_HW  0x2011A228u
#define MP_ADDR ((volatile uint32_t *)MP_HW)
static void mp_sync(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c11, 1\n dsb\n mcr p15, 0, %1, c7, c5, 0\n mcr p15, 0, %1, c7, c5, 6\n dsb\n isb"
                     :: "r"((uint32_t)MP_ADDR & ~31u), "r"(0u) : "memory");
}
static uint8_t mp_set;

static volatile uint32_t mp_hold;
static uint32_t mp_thunk[12] __attribute__((aligned(16)));
#undef MP_NEW
#define MP_NEW (0xEA000000u | ((((uint32_t)mp_thunk - (MP_HW + 8u)) >> 2) & 0x00FFFFFFu))
static void mp_on(void)
{
    mp_thunk[0] = 0xE3C20001u; mp_thunk[1] = 0xE3120A01u; mp_thunk[2] = 0x13800801u;
    mp_thunk[3] = 0xE52D1004u; mp_thunk[4] = 0xE59F1010u; mp_thunk[5] = 0xE5911000u; mp_thunk[6] = 0xE3510000u;
    mp_thunk[7] = 0x13800801u; mp_thunk[8] = 0xE49D1004u;
    mp_thunk[9] = 0xEA000000u | (((0x2011A22Cu - ((uint32_t)&mp_thunk[9] + 8u)) >> 2) & 0x00FFFFFFu);
    mp_thunk[10] = (uint32_t)&mp_hold;
    for (uint32_t a = (uint32_t)mp_thunk & ~31u; a < (uint32_t)&mp_thunk[11]; a += 32u)
        __asm__ volatile("mcr p15, 0, %0, c7, c11, 1" :: "r"(a) : "memory");
    __asm__ volatile("dsb" ::: "memory");
    if (*MP_ADDR == MP_OLD) { *MP_ADDR = MP_NEW; mp_sync(); mp_set = 1; }
}
static void mp_off(void) { if (mp_set && *MP_ADDR == MP_NEW) { *MP_ADDR = MP_OLD; mp_sync(); } mp_set = 0; }
static void hyb_on(void)
{
    if (*HYB_ADDR == 0x08u) { *HYB_ADDR = 0x09u; hyb_set = 1; }
    if (set_dg & 1u)
    mp_on();
}
static void hyb_off(void)
{
    mp_off();
    if (hyb_set && *HYB_ADDR == 0x09u) *HYB_ADDR = 0x08u;
    hyb_set = 0;
}
static int slp, woke;
static uint32_t off_t0, hp_kb;
static int a_init(const app_host_t *h)
{
    H = h;
    if (!micq) micq = (h->aux && h->aux_size >= MICQ * 2u) ? (int16_t *)h->aux : (int16_t *)h->alloc(MICQ * 2u);
    if (!micq) return -1;
    if (!R) R = (m17rx_t *)h->alloc(sizeof(m17rx_t));
    if (!fq) fq = (int16_t *)h->alloc(FQ * sizeof(int16_t));
    if (!R || !fq) { mem_fail = 1; return 0; }             /* okno pokaze blad, nic nie dziala */
    mem_fail = 0; fq_r = fq_w;
    m17rx_init(R, on_event, 0);

    m17rx_set_cal(R, m17_cal_ic705);
    R->poll = calc_poll;
    if (h->abi >= 14u) {
        HW = (app_host_t *)h;
        if (!txb) txb = (int16_t *)h->alloc(TXB * sizeof(int16_t));
        if (!txq) txq = (m17tx_ring_t *)h->alloc(sizeof(m17tx_ring_t));
        if (txb && txq) { tx_sess_my = h->tx_sess; tx_on = 0; HW->tx_mask = TXB - 1u; HW->tx_w = HW->tx_r; HW->tx_buf = txb; }
        if (h->abi >= 15u) HW->rec_off = 0;
    }
    if (h->abi >= 11u) {                                   /* ABI 11: odtwarzanie (obraz v96) */
        HW = (app_host_t *)h;
        if (!pbuf) pbuf = (int16_t *)h->alloc(PLAY * sizeof(int16_t));
        if (pbuf && m17c2_init(h->alloc)) {
            HW->play_mask = PLAY - 1u; HW->play_w = HW->play_r;
            HW->play_buf = pbuf;
            voice_ok = 1;
            if (h->abi >= 13u && h->clk8k) m17c2_set_poll(c2_poll);
            if (!woke) beep();
        }
    }
    if (!set_ld && h->abi >= 6u && h->log_read) set_ld = 1;
    if (!woke) {                                           /* sonda sterty raz po starcie */
        for (uint32_t k = 256u; k >= 4u; k /= 2u) { void *p = h->alloc(k * 1024u); if (p) { h->release(p); hp_kb = k; break; } }
    }
    hyb_on();
    return 0;
}

static uint8_t fr_rx, fr_n; static uint32_t fr_sess = 0xFFFFFFFFu;
static void fr_step(void)
{
    if (!H->log_write || fr_n >= 12u || H->log_state() == 1) return;
    int tx = tx_on && (H->tx_live - tx_t0) > 4000u;
    if (tx ? (H->tx_sess == fr_sess) : (fr_rx || ticks < 400u)) return;
    const volatile uint32_t *f = (const volatile uint32_t *)0x204987C0u;
    char *o = cap_line; o = put(o, tx ? "M17FRM TX t" : "M17FRM RX t");
    o = num(o, set_dg);
    for (uint32_t i = 0; i < 24u; i++) { *o++ = ' '; o = hex8(o, f[i]); }
    *o++ = '\n';
    if (H->log_write(cap_line, (uint32_t)(o - cap_line)) == 0) { fr_n++; if (tx) fr_sess = H->tx_sess; else fr_rx = 1; }
}

static char pan_last[48];
static void pan_step(void)
{
    if (H->abi < 22u || !H->dv_pan) return;
    char to2[10], fr[16], fr2[8], k[48], *o;
    int rx = !tx_on && cur.src[0] && heard[0].call[0] && now_sec() - heard[0].sec <= 3u;
    cpy(to2, rx ? cur.dst : set_dst_get(), sizeof to2);
    o = fr;
    if (rx) o = put(o, cur.src); else { tx_call_get(); o = put(o, "M17"); if (tx_call[0]) { *o++ = ' '; o = put(o, tx_call); } }
    *o = 0;
    o = put(fr2, "CAN "); o = num(o, set_can); *o = 0;
    o = k; o = put(o, to2); *o++ = 1; o = put(o, fr); *o++ = 1; o = put(o, fr2); *o = 0;
    if (same(k, pan_last)) return;
    cpy(pan_last, k, sizeof pan_last);
    H->dv_pan("M17", to2, fr, fr2);
}
static char row_last[24];
static void row_step(void)
{
    static uint32_t row_t;
    if (H->abi < 21u || !H->dv_row || ((++row_t) & 127u)) return;
    char b[24], *o = b;
    if (tx_on) { o = put(o, "DST: "); o = put(o, set_dst_get()); }
    else if (cur.src[0] && heard[0].call[0] && now_sec() - heard[0].sec <= 3u) { o = put(o, cur.src); o = put(o, " > "); o = put(o, cur.dst); }
    *o = 0;
    pan_step();
    if (same(b, row_last)) return;
    cpy(row_last, b, sizeof row_last);
    H->dv_row(b, (uint32_t)(o - b));
}
static void a_tick(void)
{
    int16_t b[48];
    uint32_t got = 0;
    ticks++;
    fr_step();
    if (H->abi >= 15u && H->clk8k) {
        if (H->radio_mode & 1u) { off_t0 = clk8(); if (slp) { slp = 0; woke = 1; a_init(H); sig++; } }
        else if (!slp && clk8() - off_t0 > 16000u) { slp = 1; a_stop(); sig++; }
        if (slp) return;
    }
    if (!R || !fq) return;
    if (H->abi >= 14u) { tx_step(); if (tx_on) pm_t = ticks; }
    row_step();
    mp_hold = ticks - pm_t < 420u;                          /* 22:08: wyciszenie FM w TX i 0,3 s po nim (ramka przejsciowa) */
    gps_step();
    y_clk = clk8(); last_pc = 1u;                          /* gospodarz oddal procesor przed tickiem (OS_DELAY) */
    drain(0);

    if (H->abi >= 13u && fq_w - fq_r > SKIP_HI) { v_skip += (fq_w - fq_r - 320u) / 8u; fq_r = fq_w - 320u; n_skip++; }
    got = fq_w - fq_r;                                    /* zaleglosc = ile czeka do obrobki */
    while (fq_w != fq_r) {
        uint32_t n = 0;
        while (n < 48 && fq_r != fq_w) b[n++] = fq[fq_r++ & (FQ - 1)];
        R->lean = H->abi >= 13u && m17app_backlog2() > LEAN_HI;
#ifndef M17APP_COLD_LIM
#define M17APP_COLD_LIM 0
#endif
        R->cold_lim = M17APP_COLD_LIM;
        m17rx_push(R, b, (int)n);
        nsamp += n;
        if (voice_ok && pq_w - pq_r >= 2u) voice_step();

        if ((++n_push & 7u) == 0 || H->abi >= 13u) calc_poll(0);   /* ABI 13: tanie, spi tylko co 2 ms */
    }
    /* pierwsze odczyty po wczytaniu funkcji: gospodarz oddaje zaleglosc z calego pierscienia,
       a pozycja startowa 0 wyglada jak "zgubione" wszystko od wlaczenia radia (radio 2026-12-09:
       "busy 512ms lost 401071ms" -- artefakt, nie obciazenie) -- nie liczymy ich */
    gap_mark(2u);
    if (voice_ok) voice_step();
    gap_mark(3u);
    set_ed_poll();
    if (!set_work()) { cap_step(); gap_log_step(); }
    gap_mark(4u);
    if (ticks <= 64) { hlost = 0; return; }
    if (got > maxbl) maxbl = got;                         /* najdluzsza zaleglosc = najdluzsze liczenie */
    if ((ticks & 1023u) == 0) sig++;                       /* odswiezenie zegarow na liscie */
}

static int receiving(void) { return R && R->locked && ticks - cur.last_tick < 2000u; }

static int a_line_diag(int k, char *o)
{
    char *s = o;
    int col = 0;
    if (mem_fail) {
        if (k == 0) { o = put(o, "M17: NO MEMORY ("); o = num(o, (uint32_t)sizeof(m17rx_t)); o = put(o, " B)"); col = C_RED; }
        *o = 0; return (int)(o - s) | APP_COL(col);
    }
    switch (k) {
    case 0:
        o = put(o, "M17 RX  ");
        if (receiving()) { o = put(o, "RECEIVING"); col = C_GREEN; }
        else o = put(o, "LISTENING");
        break;
    case 1:
        if (cur.src[0]) {
            o = put(o, cur.src); o = put(o, " > "); o = put(o, cur.dst);
            if (cur.via_lich) o = put(o, " (L)");
            col = receiving() ? C_YELLOW : 0;
        } else o = put(o, "FM mode, squelch open");
        break;
    case 2:
        o = put(o, "frames "); o = num(o, cur.frames); o = put(o, " / total "); o = num(o, frames_total);
        o = put(o, " lv"); o = num(o, lv_show);
        break;
    case 4:
        if (!R) break;
        o = put(o, "sy"); o = num(o, R->st.syncs); o = put(o, " ok"); o = num(o, R->st.str_ok);
        o = put(o, " bad"); o = num(o, R->st.str_bad); o = put(o, " lo"); o = num(o, R->st.lost);
        o = put(o, " c"); o = num(o, R->st.cold_ok); *o++ = '/'; o = num(o, R->st.cold);
        col = C_GREY;
        break;
    case 3: {
        int i = k - 3 + scroll;
        if (i < NHEARD && heard[i].call[0]) {
            uint32_t t = heard[i].sec;
            o = two(o, t / 3600u); *o++ = ':'; o = two(o, t / 60u % 60u); *o++ = ' ';
            o = put(o, heard[i].call); *o++ = ' '; o = num(o, heard[i].frames); o = put(o, " fr");
        } else if (k == 3 && !heard[0].call[0]) o = put(o, "no stations yet");
        break; }
    case 6:
        o = put(o, R && R->have_cal ? "CAL ok" : "CAL none");
        if (H->abi >= 13u && H->clk8k) {                   /* najdluzszy odcinek bez oddania; braki dzwieku od radia */
            o = put(o, " gap"); o = num(o, gap_max / 8u);
            o = put(o, " dr"); o = num(o, dr_n); *o++ = '/'; o = num(o, dr_max / 8u); o = put(o, "ms");
            if (dr_n) col = C_ORANGE;
            o = put(o, " s2 "); o = num(o, s2_turns); *o++ = '/'; o = num(o, s2_ndisc);
            break;
        }
        o = put(o, "  busy "); o = num(o, maxbl / 8u); o = put(o, "ms");
        { uint32_t now = (fq_w - fq_r) / 8u;               /* zaleglosc teraz: >0,1 s = liczy dlugo */
          if (now > 100u) { o = put(o, " now "); o = num(o, now); o = put(o, "ms"); col = C_ORANGE; break; } }   /* <= 34 znaki */
        if (hlost) { o = put(o, " lost "); o = num(o, hlost / 8u); o = put(o, "ms"); col = C_ORANGE; }
        break;
    case 5:
        if (!voice_ok) { o = put(o, H->abi >= 11u ? "VOICE: no memory" : "VOICE: needs image v96"); col = C_GREY; break; }
        o = put(o, "VOICE "); o = num(o, v_frames); o = put(o, "fr play "); o = num(o, HW->play_r / 8u); o = put(o, "ms");
        if (v_rej) { o = put(o, " rej"); o = num(o, v_rej); }
        if (v_mute) { o = put(o, " mut"); o = num(o, v_mute); }
        if (v_drop) { o = put(o, " dq"); o = num(o, v_drop); col = C_ORANGE; }     /* kolejka ladunkow pelna */
        if (v_dropp) { o = put(o, " dp"); o = num(o, v_dropp); col = C_ORANGE; }   /* pierscien pelny mimo przyciecia */
        if (v_trim) { o = put(o, " tr"); o = num(o, v_trim); }
        break;
    default: return 0;
    }
    *o = 0;
    return (int)(o - s) | APP_COL(col);
}

#define VAL_X   112
#define SET_VX  190
#define GDY     (-6)
#define BARDY   0
#define BARX    VAL_X
#define BARW    210
#define ROWY(k) (27 + 21 * (k))
static char *tab(char *o, int x) { *o++ = APP_TAB; *o++ = (char)(x / 2); return o; }
static char *heard_txt(char *o, int i)
{
    uint32_t t = heard[i].sec;
    o = two(o, t / 3600u); *o++ = ':'; o = two(o, t / 60u % 60u); *o++ = ' '; *o++ = ' ';
    o = put(o, heard[i].call);
    return o;
}
static uint32_t sig_pct(void) { uint32_t n = cur.good + cur.mut; return n ? cur.good * 100u / n : 0u; }
static int a_line_main(int k, char *o)
{
    char *s = o;
    int col = 0, rx = receiving();
    switch (k) {
    case 0: o = put(o, "M17"); o = tab(o, VAL_X);
        if (tx_on) { o = put(o, "TRANSMITTING"); col = C_RED; } else { o = put(o, rx ? "RECEIVING" : "LISTENING"); col = rx ? C_GREEN : 0; }
        break;
    case 1: o = put(o, "FROM"); o = tab(o, VAL_X);
        if (tx_on) { o = put(o, tx_call); col = C_RED; break; }
        o = put(o, cur.src[0] ? cur.src : "-"); col = rx ? C_YELLOW : 0; break;
    case 2: o = put(o, "TO"); o = tab(o, VAL_X); o = put(o, tx_on ? set_dst : cur.dst[0] ? cur.dst : "-"); break;
    case 3:
        if (tx_on) { o = put(o, "TX"); o = tab(o, VAL_X); o = put(o, tx_mic > 0 ? "audio " : "test tone "); if (H->abi >= 15u) { *o++ = (char)('A' + (HW->rec_off & 7u)); *o++ = ' '; } o = num(o, (H->tx_live - tx_t0) / 1333u); *o++ = 's'; break; }
        o = put(o, "SIGNAL");
        if (cur.good + cur.mut) { o = tab(o, BARX + BARW + 10); o = num(o, sig_pct()); *o++ = '%'; }
        break;
    case 4: case 5: {
        int i = k - 4 + scroll;
        if (k == 5 && H->abi >= 14u && tx_err) { o = put(o, "TX: set MY CALL"); col = C_ORANGE; break; }
        if (k == 5 && H->abi >= 14u && !(txb && txq)) { o = put(o, "TX: no memory"); col = C_ORANGE; break; }
        if (k == 5 && H->abi >= 14u && H->tx_gate && H->tx_gate() != 0) { o = put(o, "PTT = FM (DATA MOD not WLAN)"); col = C_ORANGE; break; }
        if (k == 5 && meta_ok()) {
            int n = 52; while (n > 0 && mtxt[n - 1] == ' ') n--;
            o = put(o, "TEXT"); o = tab(o, VAL_X); for (int j = 0; j < n && j < 24; j++) *o++ = mtxt[j];
            col = C_YELLOW; break;
        }
        if (k == 5 && (mecd[0] || mpos[0])) {
            o = put(o, mecd[0] ? "ORIG" : "QTH"); o = tab(o, VAL_X); o = put(o, mecd[0] ? mecd : mpos);
            if (mecd[0] && mpos[0]) { *o++ = ' '; o = put(o, mpos); }
            col = C_YELLOW; break;
        }
        if (k == 4) o = put(o, "HEARD");
        if (i < NHEARD && heard[i].call[0]) { o = tab(o, VAL_X); o = heard_txt(o, i); }
        else if (k == 4 && !heard[0].call[0]) { o = tab(o, VAL_X); o = put(o, "no stations yet"); col = C_GREY; }
        break; }
    case 6:
        if (H->abi >= 14u && tx_err) { o = put(o, "TX: set MY CALL"); col = C_ORANGE; break; }
        if (H->abi >= 14u && !(txb && txq)) { o = put(o, "TX: no memory"); col = C_ORANGE; break; }
        if (H->abi >= 14u && H->tx_gate && H->tx_gate() != 0) { o = put(o, "PTT=FM voice (DATA MOD not WLAN)"); col = C_ORANGE; break; }
        o = put(o, "lost "); o = num(o, dr_n); o = put(o, " mut "); o = num(o, v_mute);
        o = put(o, " skip "); o = num(o, n_skip);

        col = C_GREY; break;
    default: return 0;
    }
    *o = 0;
    return (int)(o - s) | APP_COL(col);
}
static app_rect_t gfx_buf[8];
static int a_gfx(const app_rect_t **out)
{
    int n = 0;
    if (m17app_page == 0 && !mem_fail) {
        int rx = receiving();
        (void)rx;
        if (!tx_on) gfx_buf[n++] = (app_rect_t){ BARX, (int16_t)(ROWY(3) + BARDY + GDY), BARW, 10, C_DGREY, { 0 } };            /* tlo paska */
        if (!tx_on && cur.good + cur.mut) {
            uint32_t p = sig_pct();
            gfx_buf[n++] = (app_rect_t){ BARX, (int16_t)(ROWY(3) + BARDY + GDY), (int16_t)(BARW * (int)p / 100), 10,
                                         (uint8_t)(p >= 90u ? C_GREEN : p >= 60u ? C_YELLOW : C_RED), { 0 } };
        }
    }
    *out = gfx_buf;
    return n;
}

static int a_line_set(int k, char *o)
{
    char *s = o; int col = 0;
    switch (k) {
    case 0: o = put(o, "M17 MENU"); break;
    case 5: o = put(o, set_ld == 1 || set_ld == 2 ? "loading..." : set_dirty == 1 || set_dirty == 2 ? "saving..." : set_ld < 0 ? "card error" : "touch a line to change it"); col = C_GREY; break;
    case 1: o = put(o, "TO"); o = tab(o, SET_VX); o = put(o, set_edw ? "typing..." : set_tname()); col = C_YELLOW; break;
    case 2: o = put(o, "MODULE"); o = tab(o, SET_VX); if (set_to == 2u) *o++ = (char)('A' + set_mod % 26u); else { o = put(o, "- (reflector only)"); col = C_GREY; } break;
    case 3: o = put(o, "CAN"); o = tab(o, SET_VX); o = num(o, set_can); break;
    case 4: o = put(o, "TX LEVEL"); o = tab(o, SET_VX); o = num(o, lvl_tab[set_lvl % 5u]); *o++ = '%'; break;
    case 6: o = put(o, set_ld == 1 || set_ld == 2 ? "loading..." : set_dirty == 1 || set_dirty == 2 ? "saving..." : set_ld < 0 ? "card error" : "touch a line to change it"); col = C_GREY; break;
    default: return 0;
    }
    *o = 0;
    return (int)(o - s) | APP_COL(col);
}

#define TL_MAX (4 + NHEARD + 1)
static uint8_t tl_c, tl_s, tl_n, tl_k[TL_MAX];          /* kursor, przewiniecie, liczba, rodzaj: 0..3 cel, 4+i slyszany, 15 klawiatura */

static char tl_seen[10], rh_seen[10];
static void tl_seen_upd(void);
static void tl_build(void)
{
    tl_n = 0; tl_k[tl_n++] = 0; tl_k[tl_n++] = 1; tl_k[tl_n++] = 2;
    if (set_call[0]) tl_k[tl_n++] = 3;
    for (uint8_t i = 0; i < NHEARD; i++)
        if (heard[i].call[0] && !(set_call[0] && same(heard[i].call, set_call))) tl_k[tl_n++] = (uint8_t)(4u + i);
    if (H->abi >= 17u && H->edit_text) tl_k[tl_n++] = 15;
    if (tl_c >= tl_n) tl_c = 0;
}
static void tl_open(void) { tl_c = 0; tl_s = 0; tl_build(); for (uint8_t i = 0; i < tl_n; i++) if (tl_k[i] == set_to) tl_c = i; m17app_page = 3; tl_seen_upd(); }
static void tl_move(int d) { tl_c = (uint8_t)((tl_c + tl_n + d) % tl_n); if (tl_c < tl_s) tl_s = tl_c; if (tl_c >= tl_s + 5u) tl_s = (uint8_t)(tl_c - 4u); tl_seen_upd(); }
static void tl_seen_upd(void) { uint8_t t = tl_k[tl_c]; if (t >= 4u && t < 15u) { cpy(tl_seen, heard[t - 4u].call, 10); tl_seen[9] = 0; } else tl_seen[0] = 0; }
static void tl_pick(void)
{
    uint8_t k = tl_k[tl_c];
    set_tprev = set_to;
    if (k <= 3u) set_to = k;
    else if (k == 15u) { set_to = 3u; set_ed_open(); if (!set_edw) set_to = set_tprev; }
    else { cpy(set_call, tl_seen[0] ? tl_seen : heard[k - 4u].call, 10); set_call[9] = 0; set_to = 3u; }
    set_dirty = 3; m17app_page = 2;
}
static int a_line_tl(int k, char *o)
{
    char *s = o; int col = 0;
    if (k == 0) { o = put(o, "TO SELECT"); o = tab(o, 280); o = put(o, "< BACK"); col = C_GREY; }
    else if (k <= 5) {
        uint32_t i = tl_s + (uint32_t)k - 1u;
        if (i >= tl_n) return 0;
        uint8_t t = tl_k[i];
        *o++ = i == tl_c ? '>' : ' '; *o++ = ' ';
        if (t == 2u) { o = put(o, "M17-M17 "); *o++ = (char)('A' + set_mod % 26u); }
        else if (t == 3u) { o = put(o, set_call); o = tab(o, VAL_X); o = put(o, "SAVED"); }
        else if (t == 15u) o = put(o, "CALL...");
        else if (t >= 4u) { o = put(o, heard[t - 4u].call); o = tab(o, VAL_X); o = put(o, "HEARD"); }
        else o = put(o, set_tn[t]);
        if (i == tl_c) tl_seen_upd();
        col = i == tl_c ? C_YELLOW : (t == set_to && t <= 3u ? C_GREEN : 0);
    }
    else if (k == 6) { o = put(o, "UP / DOWN = choose,  OK = select"); col = C_GREY; }
    else return 0;
    *o = 0;
    return (int)(o - s) | APP_COL(col);
}

static uint8_t rh_c;
static int rh_n(void) { int n = 0; while (n < NHEARD && heard[n].call[0]) n++; return n; }
static void rh_set(int c) { rh_c = (uint8_t)c; if (c < rh_n()) { cpy(rh_seen, heard[c].call, 10); rh_seen[9] = 0; } else rh_seen[0] = 0; }
static int a_line_rh(int k, char *o)
{
    char *s = o; int col = 0, n = rh_n();
    if (k == 0 && rh_seen[0] && (rh_c >= n || !same(heard[rh_c].call, rh_seen)))
        for (int j = 0; j < n; j++) if (same(heard[j].call, rh_seen)) { rh_c = (uint8_t)j; break; }
    if (rh_c < n) { cpy(rh_seen, heard[rh_c].call, 10); rh_seen[9] = 0; }
    if (k == 0) { o = put(o, "RX HISTORY"); o = tab(o, 280); o = put(o, "< BACK"); col = C_GREY; }
    else if (k <= 4) {
        int i = k - 1;
        if (i >= n) { if (!n && k == 1) { o = put(o, "  no stations yet"); col = C_GREY; } else return 0; }
        else { *o++ = i == rh_c ? '>' : ' '; *o++ = ' '; o = heard_txt(o, i); col = i == rh_c ? C_YELLOW : 0; }
    }
    else if (k == 5) {
        if (rh_c >= n) return 0;
        o = put(o, "  > "); o = put(o, heard[rh_c].dst);
        if (heard[rh_c].txt[0]) { *o++ = ' '; *o++ = ' '; o = put(o, heard[rh_c].txt); }
        col = C_GREY;
    }
    else if (k == 6) { o = put(o, "UP / DOWN = station,  REPLY"); col = C_GREY; }
    else return 0;
    *o = 0;
    return (int)(o - s) | APP_COL(col);
}
static void rh_reply(void)
{
    if (rh_c >= rh_n() && !rh_seen[0]) return;
    set_tprev = set_to; cpy(set_call, rh_seen[0] ? rh_seen : heard[rh_c].call, 10); set_call[9] = 0;
    set_to = 3u; set_dirty = 1; m17app_page = 0;
}

static int a_line_btn(int k, char *o)
{
    static const char *const lab[5][3] = {
        { "HIST", "MENU", "INFO" },         /* 31.12: jak w DMR -- MENU */
        { "UP", "DOWN", "BACK" },
        { "TO", "CAN", "BACK" },            /* 31.12: proste MENU -- wiersze sa przyciskami, tu skroty */
        { "UP", "DOWN", "OK" },             /* 3 TO SELECT */
        { "UP", "DOWN", "REPLY" } };         /* 4 RX HISTORY */
    char *s = o; int pg = m17app_page <= 4 ? m17app_page : 1;
    static const char *const lab2[5][2] = { { "TO", "REPLY" }, { "RESET", "" }, { "CAN-", "LEVEL" }, { "BACK", "" }, { "BACK", "" } };
    if (k >= 10) { o = put(o, lab2[pg][k - 10]); *o = 0; return (int)(o - s); }
    if (pg == 2) { o = put(o, k == 7 ? "TO" : k == 8 ? "CAN+" : "BACK"); *o = 0; return (int)(o - s); }
    o = put(o, lab[pg][k - 7]); *o = 0;
    return (int)(o - s);
}
#define BTN_LAST 11
static int a_line(int k, char *o) { if (k >= 7 && k <= BTN_LAST) return mem_fail ? 0 : a_line_btn(k, o); return mem_fail ? a_line_diag(k, o) : m17app_page == 4 ? a_line_rh(k, o) : m17app_page == 3 ? a_line_tl(k, o) : m17app_page == 2 ? a_line_set(k, o) : m17app_page ? a_line_diag(k, o) : a_line_main(k, o); }

static uint32_t a_sig(void) { return sig + (uint32_t)set_f * 13u + (uint32_t)set_dirty * 17u + (uint32_t)set_ld * 19u + (uint32_t)m17app_page * 7919u + (cur.good + cur.mut) * 31u + (uint32_t)tx_on * 101u + (tx_on ? (H->tx_live - tx_t0) / 1333u * 7u : 0u); }

static void set_change(int d)
{
    if (set_f == 0u) { if (!set_edw) tl_open(); (void)d; return; }
    else if (set_f == 1u) { if (set_to == 2u) set_mod = (uint8_t)((set_mod + 26 + d) % 26); else return; }
    else if (set_f == 2u) set_can = (uint8_t)((set_can + 16 + d) % 16);
    else if (set_f == 3u) {
        set_dg = (uint8_t)((set_dg + 8 + d) & 7);
        if (set_dg & 1u) mp_on(); else mp_off();         /* od razu, bez ponownego wejscia w tryb */
        /* bit2: bez trybu danych (FM zwykle, zrodlo wg DATA OFF MOD) -- proba, czy MIC GAIN wtedy scisza FM */
        if (set_dg & 4u) { if (hyb_set && *HYB_ADDR == 0x09u) *HYB_ADDR = 0x08u; hyb_set = 0; }
        else if (*HYB_ADDR == 0x08u) { *HYB_ADDR = 0x09u; hyb_set = 1; }
    }
    else if (set_f == 5u) { set_msg_open(); sig++; return; }   /* G-1: TX MSG -> klawiatura (pusty ENT = OFF) */
    else set_lvl = (uint8_t)((set_lvl + 1u) % 5u);
    set_dirty = 3;                                      /* 3 = zmienione, zapis przy wyjsciu ze strony */
}
static void a_touch(int z)
{
    if (z == 18) { if (m17app_page == 3) m17app_page = 2; else { m17app_page = 0; if (set_dirty == 3) set_dirty = 1; } sig++; return; }
    if (m17app_page == 0 && z == 16) { tl_open(); sig++; return; }
    if (m17app_page == 0 && z == 17) { if (rh_n()) { rh_set(0); rh_reply(); } sig++; return; }
    if (m17app_page == 1 && z == 16) z = 2;                                  /* RESET = zerowanie licznikow */
    if (m17app_page == 2 && z == 16) { set_can = (uint8_t)((set_can + 15u) % 16u); set_dirty = 3; sig++; return; }
    if (m17app_page == 2 && z == 17) z = 3;                                  /* LEVEL = wiersz TX LEVEL */
    if ((m17app_page == 3 || m17app_page == 4) && z == 16) z = 0;            /* BACK listy */
    if (z == 16 || z == 17) return;
    if (z == 12 && !mem_fail) {                         /* LIST: ustawienia (z kazdej strony), ponownie -- wyjscie */
        if (m17app_page >= 2) { m17app_page = 0; if (set_dirty == 3) set_dirty = 1; } else m17app_page = 2;
        sig++; return;
    }
    if (m17app_page == 4) {                             /* G-2: RX HISTORY */
        int n = rh_n();
        if (z == 0) m17app_page = 0;
        else if (z == 13) rh_reply();
        else if ((z == 1 || z == 11) && n) rh_set((int)((rh_c + 1u) % (unsigned)n));
        else if (z == 10 && n) rh_set((int)((rh_c + (unsigned)n - 1u) % (unsigned)n));
        else if (z == 2) rh_reply();
        sig++; return;
    }
    if (m17app_page == 3) {
        if (z == 0) m17app_page = 2;
        else if (z == 1 || z == 11) tl_move(1);
        else if (z == 10) tl_move(-1);
        else if (z == 2 || z == 13) tl_pick();
        sig++; return;
    }
    if (m17app_page == 2) {                             /* 31.12: wiersz = pole (strefy 0..3), TO / CAN / BACK */
        if (z == 0 || z == 10) { set_f = 0; set_change(1); }
        else if (z == 1) { set_f = 1; set_change(1); }
        else if (z == 2 || z == 11) { set_f = 2; set_change(1); }
        else if (z == 3) { set_lvl = (uint8_t)((set_lvl + 1u) % 5u); set_dirty = 3; }
        else if (z == 13) { m17app_page = 0; if (set_dirty == 3) set_dirty = 1; }
        sig++; return;
    }
    if (m17app_page == 2) {
        if (z == 0) { m17app_page = 0; if (set_dirty == 3) set_dirty = 1; }
        else if (z == 1) set_f = (uint8_t)((set_f + 1u) % NSETF);
        else if (z == 2 || z == 13) set_change(1);                   /* dol albo przycisk EDIT = zmien wartosc */
        else if (z == 10) set_f = (uint8_t)((set_f + NSETF - 1u) % NSETF);
        else if (z == 11) set_f = (uint8_t)((set_f + 1u) % NSETF);
        sig++; return;
    }
    if (m17app_page == 0 && (z == 2 || z == 11)) { m17app_page = 2; sig++; return; }
    if (m17app_page == 0 && z == 10) { m17app_page = 4; rh_set(0); sig++; return; }
    if (m17app_page == 0 && z == 13) { m17app_page = 1; sig++; return; }
    if (m17app_page == 1 && z == 13) { m17app_page = 0; sig++; return; }
    if (m17app_page == 0 && z == 1) { m17app_page = 4; rh_set(0); sig++; return; }   /* G-2: srodek (lista HEARD) -> RX HISTORY */
    if (m17app_page == 0 && z == 0) m17app_page = 1;   /* widok glowny: gora -> szczegoly */
    else if (z == 0) m17app_page = 0;                              /* szczegoly: gora okna -> widok glowny */
    else if (z == 1) cap_trig('M');                                /* szczegoly: srodek -- reczny przechwyt (sonda mikrofonu) */
    else if (z == 10 && scroll > 0) scroll--;
    else if (z == 11 && scroll < NHEARD - 1) scroll++;
    else if (z == 2) { maxbl = 0; hlost = 0; gap_max = 0; dr_n = dr_max = 0; n_sleep = n_sleep_b = 0; n_skip = v_skip = 0; }             /* dolny wiersz: zeruj liczniki obciazenia */
    sig++;
}

static void a_stop(void)
{
    hyb_off();
    if (HW && txb) { HW->tx_buf = 0; if (H->abi >= 16u) HW->tx_tail &= ~1u; }                           /* ABI 14: najpierw gospodarz przestaje czytac */
    if (HW && H->abi >= 15u) HW->rec_off = 0;
    if (txb) { H->release(txb); txb = 0; } if (txq) { H->release(txq); txq = 0; }
    if (HW && voice_ok) { HW->play_buf = 0; voice_ok = 0; }    /* najpierw gospodarz przestaje czytac pierscien */
    if (pbuf) { H->release(pbuf); pbuf = 0; }
    if (cap && cap_state != 2) { H->release(cap); cap = 0; if (cap_state == 1) cap_state = 0; }
    if (R) { H->release(R); R = 0; } if (fq) { H->release(fq); fq = 0; }
}

static app_fs_t fs_desc; static uint32_t fs_sig;
static const app_fs_t *a_screen(void)
{
    uint32_t g = a_sig();
    if (g != fs_sig || !fs_desc.frame) { fs_sig = g; fs_desc.frame++; }
    fs_desc.depth = (uint32_t)(m17app_page != 0) | (H->abi >= 23u ? 15u << 8 : 0u);
    return &fs_desc;
}
#define M17_OPS_ABI 7u
const app_ops_t app_ops = { M17_OPS_ABI, a_init, a_tick, a_line, a_sig, a_touch, a_stop,
                            { 'M', '1', '7', ' ' }, { 'R', 'X', ' ', ' ' }, a_gfx, a_screen };
__attribute__((section(".app_hdr"), used)) const app_hdr_t app_hdr = {
    { 'I', 'C', '7', '0', '5', 'A', 'P', 'P' }, M17_OPS_ABI, APP_LOAD, 0, 0, 0, (uint32_t)(uintptr_t)&app_ops,
    { 'M', '1', '7', 0, 0, 0, 0, 0 }, 0, { 0 } };
