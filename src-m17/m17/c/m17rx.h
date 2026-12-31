/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
/* m17rx — odbiornik M17 z dzwieku odbiornika IC-705 (8000 probek/s, kanal 0, po filtrach FM).
 *
 * Wlasny kod projektu. Dekodowanie ramek (Viterbi, Golay, przeplot, CRC) bierze z libm17
 * (third_party/libm17, GPL-2.0-or-later, bez zmian) — sprawdzone rozwiazanie zamiast pisania
 * od zera. Tutaj jest to, czego libm17 nie ma: przejscie 8 -> 9,6 kHz, korektor toru radia
 * (DFE + RLS), wyszukiwanie slow synchronizacji, i uczenie korektora na ramkach potwierdzonych
 * przez dekoder (CRC LSF / Golay+Viterbi), z zapamietaniem nauczonego korektora (na karte SD).
 *
 * Bez malloc, bez wywolan systemowych; stan w jednej strukturze (~18 KB).
 */
#ifndef M17RX_H
#define M17RX_H
#include <stdint.h>

#ifndef M17RX_NFF
#define M17RX_NFF 24          /* wsp. czesci ulamkowo-odstepowej (2 probki/symbol) */
#endif
#ifndef M17RX_NFB
#define M17RX_NFB 16          /* wsp. sprzezenia od decyzji (8 symboli bylo za malo na ogon toru: m17_tune.py) */
#endif
#define M17RX_NW (M17RX_NFF + M17RX_NFB)
#define M17RX_NLE 64          /* dlugi korektor liniowy z modelu */
#define M17RX_BUF 4096        /* pierscien probek 9,6 kHz (~0,43 s) */

enum { M17RX_EV_LSF = 1, M17RX_EV_STREAM = 2, M17RX_EV_LOST = 3, M17RX_EV_LSF_LICH = 4 };

typedef struct {
    int type;                 /* M17RX_EV_* */
    char src[10], dst[10];    /* znaki (LSF, LSF_LICH) */
    uint16_t lsf_type;
    uint8_t meta[14];
    uint16_t fn;              /* numer ramki strumienia (bit 15 = ostatnia) */
    uint8_t data[16];         /* ladunek ramki strumienia (2 ramki Codec 2 3200) */
    uint8_t lich_cnt;
    float errs;               /* szacunek poprawionych bitow (metryka Viterbiego / 0xFFFF) */
    int iters;                /* ile przejsc korektora bylo potrzebnych (1 = od razu) */
    uint32_t pos;             /* ramka strumienia: polozenie synchronizacji w probkach 9,6 kHz (ramka = 384) */
} m17rx_event_t;

typedef void (*m17rx_cb_t)(void *user, const m17rx_event_t *ev);

typedef struct {
    uint32_t syncs, lsf_ok, lsf_bad, str_ok, str_bad, lost, trained, lich_lsf, cold, cold_ok, prov, realign, prior_ok, refit, retime, fold, ftime, restore, pretau;
} m17rx_stats_t;

#define M17RX_HH 60
#define M17RX_PK (160 + 192)
#define M17RX_NW2 (M17RX_NFF + 48)
#define M17RX_SPP 184
typedef struct {
    float try_priors_keep_h_654[2][M17RX_HH];
    float try_priors_known_656[M17RX_PK];
    float try_priors_w_688[M17RX_NW2];
    float try_priors_le_688[M17RX_NW2];
    float cold_search_known_823[M17RX_PK];
    float fine_time_hk_880[2][M17RX_HH];
    float process_frame_known_948[M17RX_PK];
    float process_frame_kn2_1025[M17RX_PK];
    float process_frame_w2_1028[M17RX_NW2];
    float process_frame_w_1045[M17RX_NW2];
    float process_frame_hs_1093[2][M17RX_HH];
    float process_frame_w_1097[M17RX_NW2];
    float process_frame_hk_1135[2][M17RX_HH];
    float process_frame_hb_1135[2][M17RX_HH];
    float process_frame_w_1140[M17RX_NW2];
    float process_frame_kn_1194[M17RX_PK];
    float process_frame_scratch_1197[M17RX_SPP];
} m17rx_scr_t;

typedef struct {
    /* przejscie 8 -> 9,6 kHz (interpolacja x6 do 48 kHz, co 5. probka) */
    float rs_hist[16];
    int rs_ph;
    /* pierscien probek 9,6 kHz i wyjscia czesci liniowej korektora (do szukania synchr.) */
    float x[M17RX_BUF];
    float y[M17RX_BUF];
    uint32_t nx;              /* ile probek 9,6 kHz przyszlo (indeks bezwzgledny) */
    /* korektor */
    float w[M17RX_NW];
    double P[M17RX_NW][M17RX_NW];
    float wcal[M17RX_NW];
    int have_cal;
    /* model toru radia (kalibracja): odpowiedz na symbol w probkach 9,6 kHz, 2 fazy x 24 */
    float h[2][60];
    float sig2;               /* szum na wyjsciu modelu (jednostki symbolu^2) */
    int have_chan;
    float hist[48];           /* ostatnie symbole poprzedniej ramki (ogon toru) */
    int hist_ok;
    uint32_t hist_c;
    double Cle[64 * 64];      /* brudnopis projektu korektora liniowego */
    float wle[64], le_s2;
    int le_dly;
    uint32_t chan_gen, le_gen;
    uint32_t ref_c; int ref_ok, rt_budget, ft_budget, ft_cool, ft_hot, pc_ok; uint32_t pc_c;
    float h_good[2][60], sig2_good; int have_good, bad_run;
    int lean;
    int cold_lim;
    float eqc_h[2][60], eqc_w[24 + 48]; double eqc_s2; int eqc_dly, eqc_nfb, eqc_ok;
    uint8_t lsfb[30];         /* znany LSF (do odtwarzania LICH) */
    uint16_t next_fn, pfn;
    int fn_valid, pfn_set;
    uint32_t pfn_c;
    int dly;                  /* polozenie okna korektora wzgledem srodka symbolu (probki) */
    uint32_t nfit;            /* ile potwierdzonych ramek (co ktora aktualizuje model) */
    double R[2][60 * 60], q[2][60];   /* 57,6 KB: stan idzie ze sterty (alloc) */   /* rownania normalne modelu (z zapominaniem) */
    /* stan ramek */
    int locked;
    uint32_t pend;            /* indeks srodka ostatniego symbolu slowa synchr. czekajacej ramki; 0 = brak */
    int pend_type;            /* 0 = LSF, 1 = strumien */
    float pend_corr;
    int misses;
    uint32_t cand;            /* kandydat synchronizacji w trybie szukania */
    float cand_corr;
    int cand_type;
    uint32_t strc[8];         /* ostatnie kandydatury slowa strumienia (potwierdzenie 40 ms) */
    int strc_i;
    uint32_t qpos[4];         /* ramki czekajace na komplet probek */
    int qtype[4];
    int nq;
    float wsync[M17RX_NFF];   /* korektor liniowy do szukania synchr. */
    int have_sync;
    int prov;
    int noisy;
    int use_hint;             /* start na zimno od korektora z modelu pozyczonego */
    float w0_hint[M17RX_NW];                /* uczenie z dodanym szumem (regularyzacja) */
    uint32_t rng;
    float wdd[M17RX_NW];
    double Pdd[M17RX_NW][M17RX_NW];
    float tI, tQ, tP, pI, pQ; int p_have;         /* wykrywacz preambuly (ton 2400 Hz) */
    int pre_run;
    uint32_t pre_last, cold_lo, cold_hi, cold_at;
    uint32_t best_c;          /* najlepsze miejsce w oknie oczekiwanej synchr. */
    uint32_t last_sync;
    /* skladanie LSF z kawalkow LICH */
    uint8_t lich_buf[30];
    uint8_t lich_have;
    int lsf_known;
    /* wyjscie */
    m17rx_cb_t cb;
    void (*poll)(void *user);   /* wolane w trakcie dlugiego liczenia (przelanie dzwieku) */
    double chA[60 * 60];        /* robocza macierz modelu toru (chan_update); w stanie, nie w .bss modulu (arena) */
    float fold[2 * 192];      /* korelacja STR skladana modulo ramka (wejscie w srodek nadania przy szumie) */
    uint32_t fold_last;
    uint32_t ph_c[8], ph_w;   /* ostatnie proby ramek strumienia: polozenie i odczytany fn (ciaglosc bez LSF) */
    uint16_t ph_fn[8];
    float e_base;
    void *user;
    m17rx_stats_t st;
    float sync_thr;           /* prog korelacji znormalizowanej, domyslnie 0,80 */
    m17rx_scr_t scr;
} m17rx_t;

void m17rx_init(m17rx_t *r, m17rx_cb_t cb, void *user);
/* probki 16-bitowe 8000/s, dowolne porcje (w radiu: 6 na porcje pierscienia) */
void m17rx_push(m17rx_t *r, const int16_t *s, int n);
/* nauczony korektor: do zapisu na karte i wczytania przy starcie (M17RX_NW liczb float) */
/* kalibracja = model toru radia (do zapisu na karte i wczytania przy starcie) */
#define M17RX_NCAL 121     /* model toru: 2 x 60 + poziom szumu */
int  m17rx_get_cal(const m17rx_t *r, float out[M17RX_NCAL]);
void m17rx_set_cal(m17rx_t *r, const float in[M17RX_NCAL]);

#endif
