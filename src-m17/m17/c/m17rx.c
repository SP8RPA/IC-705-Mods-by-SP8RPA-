/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
/* m17rx.c — patrz m17rx.h. */
#include "m17rx.h"
#include "m17rx_coef.h"
#include "m17rx_priors.h"
#include "m17.h"
#include <string.h>
#include <math.h>

/* Pierwiastek sprzetowy VFP: biblioteka funkcji z karty (apprt.c) liczy sqrt iteracyjnie
   (40 dzielen), a szukanie synchronizacji wola go co probke (9 600/s). */
#if defined(__arm__)
static inline float m_sqrtf(float x) { float r; __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x)); return r; }
static inline double m_sqrt(double x) { double r; __asm__("vsqrt.f64 %P0, %P1" : "=w"(r) : "w"(x)); return r; }
#else
#define m_sqrtf sqrtf
#define m_sqrt sqrt
#endif

#define MASK (M17RX_BUF - 1)

#define HMIN (-24)
#define HMAX 95
#define HL (HMAX - HMIN + 1)        /* 120 */
#define HH (HL / 2)                 /* 60 na faze (2 probki / symbol) */
_Static_assert(HH * HH == sizeof(((m17rx_t *)0)->chA) / sizeof(double), "chA = HH x HH");
#define NFBM 48                     /* sprzezenie od decyzji korektora z modelu: ogon do +95 */
#define ES 5.0                      /* moc symbolu (+-1, +-3 rownomiernie) */
#define CH_FORGET 0.7               /* waga starszych ramek w modelu */
#ifndef CH_ERR
#define CH_ERR 22.0f
#endif
#ifndef FOLD_THR
#define FOLD_THR 0.55f
#endif
#ifndef FOLD_W
#define FOLD_W 0.3f                 /* waga sredniej wykladniczej na ramke */
#endif
#ifndef RT_ERR
#define RT_ERR 25.0f
#endif
#ifndef CH_EVERY
#define CH_EVERY 4
#endif
#ifndef PRE_TAU_SIGN
#define PRE_TAU_SIGN 1.0f
#endif
#ifndef FT_STRIDE_B
#define FT_STRIDE_B 1
#endif
#ifndef FT_RCOOL
#define FT_RCOOL 0           /* 1 (co 4 ramki): faza 0,4 292 -> 251, zysk procesora maly */
#endif
#ifndef CH_EVERY_CLEAN
#define CH_EVERY_CLEAN 16
#endif
#ifndef CH_CLEAN_EB
#define CH_CLEAN_EB 15.0f
#endif
#define D (M17RX_NFF / 2)            /* opoznienie srodka okna korektora (probki) */
#define FRAME_SPAN (2 * 192)         /* probek 9,6 kHz na ramke */
#define PRE_TRAIN 160                /* ile symboli preambuly (z 192) uczy korektor na zimno */
_Static_assert(HH == M17RX_HH && PRE_TRAIN + 192 == M17RX_PK && NFBM + M17RX_NFF == M17RX_NW2 && SYM_PER_PLD == M17RX_SPP, "m17rx_scr_t");
#define PROV_MISSES 8
#define LAM_TRACK 0.998f
/* Poczatkowe P przy sledzeniu od nauczonego korektora. P=1 to w praktyce NLMS z krokiem ~1:
   na decyzjach korektor sie rozjezdzal (zmierzone: czysty kanal, co ~5. ramka MSE 0,004 -> 1,9). */
#ifndef P_TRACK
#define P_TRACK 0.01f
#endif
#ifndef MODEL_ADAPT
#define MODEL_ADAPT 0                /* 0: korektor z modelu staly w ramce (taniej) */
#endif
#ifndef ERR_MAX_STR
#define ERR_MAX_STR 36.0f
#endif
/* ERR_MAX_STR: ramka strumienia: max. szacunek poprawionych bitow */

/* Dlugie liczenie (szukanie LSF z modelami poczatkowymi: na komputerze do ~60 ms, w radiu
   10-20x dluzej) -- pierscien dzwieku gospodarza ma 0,5 s, wiec w trakcie liczenia odbiornik
   wola funkcje, ktora przelewa dzwiek do wlasnej kolejki (m17_app.c). */
#define POLL(r) do { if ((r)->poll) (r)->poll((r)->user); } while (0)

static m17rx_t *g_cur;
#define GPOLL() do { if (g_cur && g_cur->poll) g_cur->poll(g_cur->user); } while (0)

static const int8_t SYNC_LSF_SYM[8] = {+3, +3, +3, +3, -3, -3, +3, -3};   /* 0x55F7 */

static inline float slice4(float v)
{
    if (v >= 2.0f) return 3.0f;
    if (v >= 0.0f) return 1.0f;
    if (v >= -2.0f) return -1.0f;
    return -3.0f;
}

/* Szum dodawany przy uczeniu na znanych symbolach (regularyzacja). Bez niego korektor uczony
   na silnym sygnale odwraca filtry radia "do zera" (wspolczynniki +-6..+-11) i przy slabszym
   sygnale wzmacnia szum (zmierzone: tor typowy, kalibracja z 40 dB, odbior 14 dB: 0/25 ramek). */
#ifndef TRAIN_NOISE
#define TRAIN_NOISE 0.2f
#endif
static float tnoise(m17rx_t *r)
{
    float s = 0.0f;
    for (int i = 0; i < 4; i++) { r->rng = r->rng * 1664525u + 1013904223u; s += (float)(r->rng >> 8) * (1.0f / 16777216.0f); }
    return (s - 2.0f) * 1.7320508f * TRAIN_NOISE;        /* ~N(0, TRAIN_NOISE^2) */
}

static void eq_reset(m17rx_t *r, const float *w0, float p0)
{
    if (w0) memcpy(r->w, w0, sizeof r->w);
    else { memset(r->w, 0, sizeof r->w); r->w[D] = 1.0f; }
    memset(r->P, 0, sizeof r->P);
    for (int i = 0; i < M17RX_NW; i++) r->P[i][i] = p0;
}

void m17rx_init(m17rx_t *r, m17rx_cb_t cb, void *user)
{
    memset(r, 0, sizeof *r);
    r->cb = cb; r->user = user;
#ifndef SYNC_THR
#define SYNC_THR 0.80f
#endif
    r->sync_thr = SYNC_THR;
    r->e_base = 30.0f;                          /* bez historii: nie przesuwaj, dopoki ramki nie sa czyste */
    eq_reset(r, 0, 100.0f);
    r->wsync[D] = 1.0f;
}

int m17rx_get_cal(const m17rx_t *r, float out[M17RX_NCAL])
{
    if (!r->have_chan) return 0;
    memcpy(out, r->h, sizeof r->h);
    out[2 * HH] = r->sig2;
    return 1;
}

static int design_eq(const m17rx_t *r, double s2, int nfb, float *wout);
static void set_dly(m17rx_t *r);

#ifndef PRIOR_W
#define PRIOR_W 1.0
#endif
void m17rx_set_cal(m17rx_t *r, const float in[M17RX_NCAL])
{
    memcpy(r->h, in, sizeof r->h);
    r->sig2 = in[2 * HH];
    memcpy(r->h_good, r->h, sizeof r->h_good); r->sig2_good = r->sig2;   /* straz dziala dopiero po dobrej ramce */
    /* model z karty jako "wczesniejsze obserwacje": E[z z^T] = ES*I na probke, ~167 probek
       na faze w ramce -> ramka zapomina go tak samo jak starsza ramke */
    memset(r->R, 0, sizeof r->R); memset(r->q, 0, sizeof r->q);
    for (int ph = 0; ph < 2; ph++)
        for (int i = 0; i < HH; i++) { r->R[ph][i * HH + i] = PRIOR_W * 160.0 * 5.0; r->q[ph][i] = PRIOR_W * 160.0 * 5.0 * r->h[ph][i]; }
    r->have_chan = 1; r->have_cal = 1;
    r->chan_gen++;
    set_dly(r);
    float ws[M17RX_NFF + NFBM];
    if (!design_eq(r, r->sig2 + 0.05, 0, ws)) { memcpy(r->wsync, ws, sizeof r->wsync); r->have_sync = 1; }
}

/* --- korektor: jeden krok DFE z RLS -------------------------------------------------- */
static float eq_step(m17rx_t *r, const float *win, float *fb, float known, int adapt, int k)
{
    float u[M17RX_NW];
    memcpy(u, win, M17RX_NFF * sizeof(float));
    memcpy(u + M17RX_NFF, fb, M17RX_NFB * sizeof(float));
    float y = 0.0f;
    for (int i = 0; i < M17RX_NW; i++) y += r->w[i] * u[i];
    float ref = (known != 0.0f) ? known : slice4(y);
    if (adapt) {
        /* RLS w double: w float32 macierz P traci symetrie/dodatnia okreslonosc i korektor
           wybucha w srodku ramki (zmierzone: czysty kanal, ramka 5, MSE 0,004 -> 1,93). */
        double Pu[M17RX_NW], den = LAM_TRACK;
        for (int i = 0; i < M17RX_NW; i++) {
            double s = 0.0;
            for (int j = 0; j < M17RX_NW; j++) s += r->P[i][j] * u[j];
            Pu[i] = s; den += u[i] * s;
        }
        double e = ref - y, inv = 1.0 / den;
        for (int i = 0; i < M17RX_NW; i++) r->w[i] += (float)(Pu[i] * inv * e);
        const double il = 1.0 / LAM_TRACK;
        for (int i = 0; i < M17RX_NW; i++)
            for (int j = i; j < M17RX_NW; j++) {
                double v = (r->P[i][j] - Pu[i] * Pu[j] * inv) * il;
                r->P[i][j] = r->P[j][i] = v;                  /* symetria z definicji */
            }
        if ((k & 63) == 0) {
            double tr = 0.0;
            for (int i = 0; i < M17RX_NW; i++) tr += r->P[i][i];
            if (tr > 100.0 * M17RX_NW) {
                double s = 100.0 * M17RX_NW / tr;
                for (int i = 0; i < M17RX_NW; i++)
                    for (int j = 0; j < M17RX_NW; j++) r->P[i][j] *= s;
            }
        }
    }
    memmove(fb + 1, fb, (M17RX_NFB - 1) * sizeof(float));
    fb[0] = ref;
    return y;
}

/* Przebieg korektora po symbolach k = k0..191 ramki o srodku slowa synchr. c0.
   known[k+PRE_TRAIN] != 0 -> symbol znany (uczenie), 0 -> decyzja. soft[] = symbole 8..191. */
static void eq_run_to(m17rx_t *r, uint32_t c0, float g, int k0, int kend, const float *known, int adapt, float *soft)
{
    float fb[M17RX_NFB] = {0};
    for (int k = k0; k < kend; k++) {
        uint32_t c = c0 + 2 * k - 14;           /* srodek symbolu k */
        float win[M17RX_NFF];
        for (int j = 0; j < M17RX_NFF; j++) win[j] = g * r->x[(c + D - j) & MASK];
        if (r->noisy) for (int j = 0; j < M17RX_NFF; j++) win[j] += tnoise(r);
        float y = eq_step(r, win, fb, known[k + PRE_TRAIN], adapt, k - k0);
        if (k >= 8 && soft) soft[k - 8] = y;
    }
}

static void eq_run(m17rx_t *r, uint32_t c0, float g, int k0, const float *known, int adapt, float *soft)
{
    eq_run_to(r, c0, g, k0, 192, known, adapt, soft);
}

/* ===== Model kanalu radia i korektor wyliczany z modelu (MMSE-DFE) ========================
   Kalibracja przechowuje nie korektor, tylko ODPOWIEDZ toru radia h (jak symbol wyglada
   w probkach 9,6 kHz po filtrach FM radia). Korektor jest z niej wyliczany dla aktualnego
   poziomu szumu. Powod (zmierzone, m17_tune.py): korektor nauczony na silnym sygnale przy
   slabym wzmacnial szum (tor typowy, 10 dB: 18/100 ramek), a regularyzacja "na sztywno"
   pomagala jednym torom, szkodzila innym. Model + MMSE dla biezacego szumu robi to z definicji.
   Przy okazji: w ustalonym stanie nie ma uczenia RLS w kazdej ramce (glowny koszt procesora). */

static inline float h_at(const m17rx_t *r, int d)
{
    if (d < HMIN || d > HMAX) return 0.0f;
    int ph = d & 1;                 /* dziala tez dla ujemnych (U2) */
    return r->h[ph][(d - HMIN - ph) / 2];
}

/* Model przesuniety o ulamek probki (interpolacja Catmull-Rom po d). Kazde nadanie trafia
   w siatke probek radia z inna faza: nagranie nr 2 (2026-12-09) mialo ten sam tor co nr 1,
   ale przesuniety o ~8,5 probki -- model z nr 1 przy calkowitym przesunieciu nie dekodowal LSF. */
static void h_shift(m17rx_t *r, const float *src, float tau)
{
    float full[HL], out[HL];
    for (int d = 0; d < HL; d++) { int ph = (d + HMIN) & 1; full[d] = src[ph * HH + (d + HMIN - HMIN - ph) / 2]; }
    for (int d = 0; d < HL; d++) {
        float u = (float)d + tau;
        int i = (int)u; if (u < 0) i--;
        float f = u - (float)i;
        float p0 = (i - 1 >= 0 && i - 1 < HL) ? full[i - 1] : 0.0f, p1 = (i >= 0 && i < HL) ? full[i] : 0.0f;
        float p2 = (i + 1 >= 0 && i + 1 < HL) ? full[i + 1] : 0.0f, p3 = (i + 2 >= 0 && i + 2 < HL) ? full[i + 2] : 0.0f;
        out[d] = p1 + 0.5f * f * (p2 - p0 + f * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + f * (3.0f * (p1 - p2) + p3 - p0)));
    }
    for (int d = 0; d < HL; d++) { int ph = (d + HMIN) & 1; r->h[ph][(d + HMIN - HMIN - ph) / 2] = out[d]; }
}

/* Cholesky + rozwiazanie A x = b (A symetryczna dodatnio okreslona, n <= HH/NFF) */
static int chol_solve(double *A, double *b, int n)
{
    for (int i = 0; i < n; i++) {
        if ((i & 7) == 7) GPOLL();
        for (int j = 0; j <= i; j++) {
            double s = A[i * n + j];
            for (int k = 0; k < j; k++) s -= A[i * n + k] * A[j * n + k];
            if (i == j) { if (s <= 0.0) return -1; A[i * n + i] = m_sqrt(s); }
            else A[i * n + j] = s / A[j * n + j];
        }
    }
    for (int i = 0; i < n; i++) {           /* L y = b */
        double s = b[i];
        for (int k = 0; k < i; k++) s -= A[i * n + k] * b[k];
        b[i] = s / A[i * n + i];
    }
    for (int i = n - 1; i >= 0; i--) {      /* L^T x = y */
        double s = b[i];
        for (int k = i + 1; k < n; k++) s -= A[k * n + i] * b[k];
        b[i] = s / A[i * n + i];
    }
    return 0;
}

/* Projekt korektora: nfb = M17RX_NFB (DFE) albo 0 (liniowy, do szukania synchr.).
   Okno: u_j = x[c + D - j]; wklad symbolu k+m: h(D - j - 2m). */
static int design_eq(const m17rx_t *r, double s2, int nfb, float *wout)
{

    double *C = ((m17rx_t *)r)->chA;
    double g0[M17RX_NFF], w[M17RX_NFF];
    for (int i = 0; i < M17RX_NFF * M17RX_NFF; i++) C[i] = 0.0;
    for (int i = 0; i < M17RX_NFF; i++) C[i * M17RX_NFF + i] = s2;
    const int o = r->dly + D;                       /* okno: probki c + dly + D - j */
    for (int m = -80; m <= 80; m++) {
        if ((m & 31) == 0) GPOLL();
        if (m < 0 && -m <= nfb) continue;           /* te usuwa sprzezenie od decyzji */
        double gm[M17RX_NFF]; int nz = 0;
        for (int j = 0; j < M17RX_NFF; j++) { gm[j] = h_at(r, o - j - 2 * m); nz |= (gm[j] != 0.0); }
        if (!nz) continue;
        for (int i = 0; i < M17RX_NFF; i++)
            for (int j = 0; j < M17RX_NFF; j++) C[i * M17RX_NFF + j] += ES * gm[i] * gm[j];
    }
    for (int j = 0; j < M17RX_NFF; j++) { g0[j] = h_at(r, o - j); w[j] = ES * g0[j]; }
    if (chol_solve(C, w, M17RX_NFF)) return -1;
    double a = 0.0;
    for (int j = 0; j < M17RX_NFF; j++) a += w[j] * g0[j];
    if (a < 1e-6) return -1;
    for (int j = 0; j < M17RX_NFF; j++) wout[j] = (float)(w[j] / a);   /* bez obciazenia: symbol 1:1 */
    for (int i = 0; i < nfb; i++) {
        double s = 0.0;
        for (int j = 0; j < M17RX_NFF; j++) s += w[j] * h_at(r, o - j + 2 * (i + 1));
        wout[M17RX_NFF + i] = (float)(-s / a);
    }
    return 0;
}

static int design_eq_c(m17rx_t *r, double s2, int nfb, float *wout)
{
#ifndef M17RX_NO_EQC
    if (r->eqc_ok && r->eqc_dly == r->dly && r->eqc_s2 == s2 && r->eqc_nfb == nfb && !memcmp(r->eqc_h, r->h, sizeof r->eqc_h)) {
        memcpy(wout, r->eqc_w, sizeof(float) * (size_t)(M17RX_NFF + nfb)); return 0;
    }
#endif
    int e = design_eq(r, s2, nfb, wout);
    if (!e && nfb <= NFBM) {
        memcpy(r->eqc_w, wout, sizeof(float) * (size_t)(M17RX_NFF + nfb)); memcpy(r->eqc_h, r->h, sizeof r->eqc_h);
        r->eqc_dly = r->dly; r->eqc_s2 = s2; r->eqc_nfb = nfb; r->eqc_ok = 1;
    }
    return e;
}

/* Polozenie okna korektora wzgledem srodka symbolu: tam, gdzie odpowiedz toru jest najwieksza
   (prawdziwy IC-705: -10 probek; bez tego glowna energia symbolu wypadala poza okno). */
static void set_dly(m17rx_t *r)
{
    int best = 0; float bv = -1.0f;
    for (int d = -D; d <= D; d++) { float v = h_at(r, d); v = v < 0 ? -v : v; if (v > bv) { bv = v; best = d; } }
    r->dly = best;
}

/* Korektor z modelu (staly w ramce): okno 24 probek + dlugie sprzezenie od decyzji (NFBM symboli).
   Przebieg zaczyna sie NFBM symboli PRZED ramka (decyzje albo znana preambula), zeby ogon
   poprzednich symboli byl odjety juz od pierwszego symbolu ramki. */
static void eq_model_run(const m17rx_t *r, uint32_t c0, float g, const float *w, int nfb,
                         const float *known, float *soft)
{
    float fb[NFBM];
    memset(fb, 0, sizeof fb);
    const int o = r->dly + D;
    for (int k = -NFBM; k < 192; k++) {
        if ((k & 63) == 0) GPOLL();
        uint32_t c = c0 + 2 * k - 14;
        float y = 0.0f;
        for (int j = 0; j < M17RX_NFF; j++) y += w[j] * r->x[(c + (uint32_t)(o - j)) & MASK];
        y *= g;
        for (int i = 0; i < nfb; i++) y += w[M17RX_NFF + i] * fb[i];
        float kn = (k >= -PRE_TRAIN) ? known[k + PRE_TRAIN] : 0.0f;
        float ref = (kn != 0.0f) ? kn : slice4(y);
        memmove(fb + 1, fb, (NFBM - 1) * sizeof(float));
        fb[0] = ref;
        if (k >= 8 && soft) soft[k - 8] = y;
    }
}

/* Dlugi korektor LINIOWY z modelu (M17RX_NLE wsp., bez sprzezenia od decyzji). Na prawdziwym
   IC-705 DFE z dlugim sprzezeniem (ogon ~45 symboli) "lawinowal": jedna zla decyzja psula
   reszte ramki (zmierzone na nagraniu: ramka 1 czysta do ~70. symbolu, potem |y| do 15-20).
   Liniowy nie ma tej wady: rowny blad przez wszystkie ramki. Dekodujemy najpierw z niego. */
static int design_le(m17rx_t *r, double s2)
{
    const int N = M17RX_NLE, oo = r->dly + N / 2;
    double *C = r->Cle, w[M17RX_NLE], g0[M17RX_NLE];
#ifdef M17RX_LE_SLOW
    for (int i = 0; i < N * N; i++) C[i] = 0.0;
    for (int i = 0; i < N; i++) C[i * N + i] = s2;
    for (int m = -100; m <= 100; m++) {
        if ((m & 3) == 0) GPOLL();
        double gm[M17RX_NLE]; int nz = 0;
        for (int j = 0; j < N; j++) { gm[j] = h_at(r, oo - j - 2 * m); nz |= (gm[j] != 0.0); }
        if (!nz) continue;
        for (int i = 0; i < N; i++) if (gm[i] != 0.0)
            for (int j = 0; j < N; j++) C[i * N + j] += ES * gm[i] * gm[j];
    }
#else

    {
        double (*A)[2 * M17RX_NLE - 1] = (double (*)[2 * M17RX_NLE - 1])(r->chA + M17RX_NFF * M17RX_NFF);
        for (int p = 0; p < 2; p++) {
            GPOLL();
            for (int k = -(N - 1); k <= N - 1; k++) {
                double a = 0.0;
                int u0 = HMIN + (((HMIN - p) & 1) ? 1 : 0);
                for (int u = u0; u <= HMAX; u += 2) { int v = u + k; if (v >= HMIN && v <= HMAX) a += (double)h_at(r, u) * (double)h_at(r, v); }
                A[p][k + N - 1] = a;
            }
        }
        GPOLL();
        for (int i = 0; i < N; i++) {
            const double *Ap = A[(oo - i) & 1];
            for (int j = 0; j < N; j++) C[i * N + j] = ES * Ap[i - j + N - 1];
            C[i * N + i] += s2;
        }
    }
#endif
    for (int j = 0; j < N; j++) { g0[j] = h_at(r, oo - j); w[j] = ES * g0[j]; }
    if (chol_solve(C, w, N)) return -1;
    double a = 0.0;
    for (int j = 0; j < N; j++) a += w[j] * g0[j];
    if (a < 1e-6) return -1;
    for (int j = 0; j < N; j++) r->wle[j] = (float)(w[j] / a);
    return 0;
}

static void le_run(const m17rx_t *r, uint32_t c0, float g, float *soft)
{
    const int oo = r->dly + M17RX_NLE / 2;
    for (int k = 8; k < 192; k++) {
        uint32_t c = c0 + 2 * k - 14;
        float y = 0.0f;
        for (int j = 0; j < M17RX_NLE; j++) y += r->wle[j] * r->x[(c + (uint32_t)(oo - j)) & MASK];
        soft[k - 8] = g * y;
    }
}

/* Aktualizacja modelu toru z ramki o znanych (potwierdzonych) symbolach sy[0..191]. */
static void chan_update(m17rx_t *r, uint32_t c0, float g, const int8_t *sy)
{
    POLL(r);
    uint32_t base = c0 - 14;
    if (r->have_chan) {
        for (int ph = 0; ph < 2; ph++) {
            for (int i = 0; i < HH * HH; i++) r->R[ph][i] *= CH_FORGET;
            for (int i = 0; i < HH; i++) r->q[ph][i] *= CH_FORGET;
        }
    } else {
        memset(r->R, 0, sizeof r->R); memset(r->q, 0, sizeof r->q);
    }
    for (int n = HMAX + 1; n <= 2 * 191 + HMIN; n++) {   /* q: per probke (HH mnozen) */
        if ((n & 15) == 0) POLL(r);
        int ph = n & 1, m = (n - HMIN - ph) / 2;
        double xv = g * r->x[(base + (uint32_t)n) & MASK];
        for (int i = 0; i < HH; i++) r->q[ph][i] += sy[m - i] * xv;
    }

    for (int ph = 0; ph < 2; ph++) {
        int n0 = HMAX + 1 + ((HMAX + 1 - ph) & 1), n1 = 2 * 191 + HMIN - ((2 * 191 + HMIN - ph) & 1);
        int m0 = (n0 - HMIN - ph) / 2, m1 = (n1 - HMIN - ph) / 2;
        int32_t *F = (int32_t *)r->chA;      /* chA (60*60 double) wolne do memcpy nizej; F <= 2*60*60 int32 */
        for (int j = 0; j < HH; j++) { int32_t a = 0; for (int m = m0; m <= m1; m++) a += sy[m] * sy[m - j]; F[j] = a; F[j * HH] = a; }
        POLL(r);
        for (int i = 0; i + 1 < HH; i++)
            for (int j = i; j + 1 < HH; j++) {
                int32_t v = F[i * HH + j] + sy[m0 - 1 - i] * sy[m0 - 1 - j] - sy[m1 - i] * sy[m1 - j];
                F[(i + 1) * HH + j + 1] = v; F[(j + 1) * HH + i + 1] = v;
            }
        POLL(r);
        double *R = r->R[ph];
#ifdef M17RX_RSLOW
        for (int i = 0; i < HH * HH; i++) F[HH * HH + i] = 0;
        for (int n = n0; n <= n1; n += 2) {     /* kontrola: stara petla, porownanie z F */
            int m = (n - HMIN - ph) / 2;
            for (int i = 0; i < HH; i++) for (int j = 0; j < HH; j++) F[HH * HH + i * HH + j] += sy[m - i] * sy[m - j];
        }
        { extern int printf(const char *, ...); int nd = 0; for (int i = 0; i < HH * HH; i++) nd += F[HH * HH + i] != F[i];
          printf(nd ? "RSLOW_DIFF %d\n" : "RSLOW_SAME\n", nd); }
#endif
        for (int i = 0; i < HH * HH; i++) R[i] += (double)F[i];
    }
    double res = 0.0; int cnt = 0;
    for (int ph = 0; ph < 2; ph++) {
        double *A = r->chA, b[HH], tr = 0.0;
        memcpy(A, r->R[ph], sizeof r->chA); memcpy(b, r->q[ph], sizeof b);
        for (int i = 0; i < HH; i++) tr += A[i * HH + i];
        for (int i = 0; i < HH; i++) A[i * HH + i] += 1e-4 * tr / HH;
        POLL(r);
        if (chol_solve(A, b, HH)) return;
        for (int i = 0; i < HH; i++) r->h[ph][i] = (float)b[i];
    }
    for (int n = HMAX + 1; n <= 2 * 191 + HMIN; n++) {
        if ((n & 15) == 0) POLL(r);
        double e = g * r->x[(base + (uint32_t)n) & MASK];
        for (int d = HMIN; d <= HMAX; d++) if (((n - d) & 1) == 0) e -= h_at(r, d) * sy[(n - d) / 2];
        res += e * e; cnt++;
    }
    r->sig2 = (float)(res / cnt);
    POLL(r);
    r->have_chan = 1;
    r->chan_gen++;
    set_dly(r);
    float ws[M17RX_NFF + NFBM];
    if (!design_eq(r, r->sig2 + 0.05, 0, ws)) { memcpy(r->wsync, ws, sizeof r->wsync); r->have_sync = 1; }
}

/* --- ponowne zakodowanie zdekodowanej ramki -> znane symbole do uczenia ----------------- */
static void map_frame(int8_t out[192], uint16_t sync, const uint8_t enc_bits[368])
{
    uint32_t n = 0;
    gen_syncword_i8(out, &n, sync);
    for (uint16_t i = 0; i < SYM_PER_PLD; i++) {
        const uint8_t rr = (uint8_t)(rand_seq[i / 4] << (2 * (i % 4)));
        uint8_t b1 = enc_bits[intrl_seq[2 * i]] ^ ((rr >> 7) & 1);
        uint8_t b0 = enc_bits[intrl_seq[2 * i + 1]] ^ ((rr >> 6) & 1);
        out[n++] = symbol_map[b1 * 2 + b0];
    }
}

typedef struct {
    int ok;
    float errs;
    lsf_t lsf;
    uint8_t data[16], lich[5], lich_cnt;
    uint8_t rlich[5], rcnt;                  /* G-3: LICH tak, jak go odczytano (przed fix_lich) -- do skladania nowego META */
    uint16_t fn;
} dec_t;

static void decode(int type, const float *soft, dec_t *d)
{
    memset(d, 0, sizeof *d);
    if (type == 0) {
        uint32_t e = decode_LSF(&d->lsf, soft);
        d->errs = (float)e / 65535.0f;
        d->ok = (LSF_CRC(&d->lsf) == (uint16_t)((d->lsf.crc[0] << 8) | d->lsf.crc[1]));
    } else {
        uint32_t e = decode_str_frame(d->data, d->lich, &d->fn, &d->lich_cnt, soft);
        d->errs = (float)e / 65535.0f;
        memcpy(d->rlich, d->lich, 5); d->rcnt = d->lich_cnt;

        d->ok = 0;
    }
}

static void reencode(int type, const dec_t *d, int8_t out[192])
{
    uint8_t enc[SYM_PER_PLD * 2];
    if (type == 0) {
        conv_encode_LSF(enc, &d->lsf);
        map_frame(out, SYNC_LSF, enc);
    } else {
        uint8_t l6[6], le[12];
        memcpy(l6, d->lich, 5);
        l6[5] = (uint8_t)(d->lich_cnt << 5);
        encode_LICH(le, l6);
        unpack_LICH(enc, le);
        conv_encode_stream_frame(&enc[96], d->data, d->fn);
        map_frame(out, SYNC_STR, enc);
    }
}

static void emit_lsf(m17rx_t *r, int ev_type, const lsf_t *l, int iters)
{
    m17rx_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = ev_type;
    decode_callsign_bytes(ev.src, l->src);
    decode_callsign_bytes(ev.dst, l->dst);
    ev.lsf_type = (uint16_t)((l->type[0] << 8) | l->type[1]);
    memcpy(ev.meta, l->meta, sizeof ev.meta);
    ev.iters = iters;
    if (r->cb) r->cb(r->user, &ev);
}

static void lost(m17rx_t *r)
{
    if (r->locked) {
        r->st.lost++;
        m17rx_event_t ev; memset(&ev, 0, sizeof ev); ev.type = M17RX_EV_LOST;
        if (r->cb) r->cb(r->user, &ev);
    }
    r->locked = 0; r->misses = 0; r->lich_have = 0; r->prov = 0;   /* LSF zostaje: ta sama stacja */
    r->fn_valid = 0; r->pfn_c = 0;
}

/* Ocena kandydata na zimno: korektor od zera, uczony na 96 symbolach preambuly + 8 symbolach
   slowa LSF (wszystko znane); wynik = blad sredniokwadratowy na ostatnich 16 znanych symbolach. */
static float cold_score(m17rx_t *r, uint32_t c0, float g)
{
    float fb[M17RX_NFB] = {0};
    float mse = 0.0f;
    eq_reset(r, 0, 100.0f);
    for (int k = -PRE_TRAIN; k < 8; k++) {
        uint32_t c = c0 + 2 * k - 14;
        float win[M17RX_NFF];
        for (int j = 0; j < M17RX_NFF; j++) win[j] = g * r->x[(c + D - j) & MASK];
        float s = (k < 0) ? ((k & 1) ? -3.0f : 3.0f) : (float)SYNC_LSF_SYM[k];
        float u[M17RX_NW], y = 0.0f;
        memcpy(u, win, sizeof win); memcpy(u + M17RX_NFF, fb, sizeof fb);
        for (int i = 0; i < M17RX_NW; i++) y += r->w[i] * u[i];
        if (k >= -8) mse += (y - s) * (y - s);
        eq_step(r, win, fb, s, 1, k + PRE_TRAIN);
    }
    return mse / 16.0f;
}

static float frame_gain(const m17rx_t *r, uint32_t c0)
{
    double acc = 0.0;
    uint32_t a = c0 - 14 - D, b = c0 - 14 + 2 * 191 + D;
    for (uint32_t i = a; i <= b; i++) { float v = r->x[i & MASK]; acc += (double)v * v; }
    return (float)m_sqrt(5.0 / (acc / (double)(b - a + 1) + 1e-12));
}

static int process_frame(m17rx_t *r, uint32_t c0, int type);
static void lsf_store(m17rx_t *r, const lsf_t *l);
static void fix_lich(const m17rx_t *r, int type, dec_t *d);
static int frame_ok(m17rx_t *r, int type, const dec_t *d, uint32_t c0);

/* Pierwszy odbior w zyciu radia: zanim sa wlasne pomiary, probujemy modeli toru z zakresu
   wiarygodnych torow FM (m17rx_priors.h). Model "pozyczony" na czas jednej ramki: jesli LSF
   przejdzie CRC, model jest liczony od nowa wylacznie z tej ramki (pozyczony znika). */

static float at2(float y, float x)
{
    float ax = fabsf(x), ay = fabsf(y);
    if (ax < 1e-30f && ay < 1e-30f) return 0.0f;
    float z = ay <= ax ? ay / ax : ax / ay, z2 = z * z;
    float a = z * (0.99997726f + z2 * (-0.33262347f + z2 * (0.19354346f + z2 * (-0.11643287f + z2 * (0.05265332f + z2 * -0.01172120f)))));
    if (ay > ax) a = 1.57079633f - a;
    if (x < 0) a = 3.14159265f - a;
    return y < 0 ? -a : a;
}
static float pre_tau(const m17rx_t *r)
{
    float hI = 0.0f, hQ = 0.0f;
    for (int n = 0; n < 4; n++) {             /* y[n] = 3 sum_{d = n mod 2} h(d) (-1)^((n-d)/2), okres 4 */
        float y = 0.0f;
        for (int d = HMIN + ((n - HMIN) & 1); d <= HMAX; d += 2) y += h_at(r, d) * ((((n - d) / 2) & 1) ? -3.0f : 3.0f);
        switch (n) { case 0: hI += y; break; case 1: hQ -= y; break; case 2: hI -= y; break; default: hQ += y; }
    }
    float dph = at2(hQ, hI) - at2(r->pQ, r->pI);          /* (p + tau) * pi/2 */
    float u = dph / 1.57079633f;
    u -= (float)(int)(u < 0 ? u - 0.5f : u + 0.5f);        /* czesc ulamkowa w [-0,5; 0,5] */
    return PRE_TAU_SIGN * u;
}

static int try_priors(m17rx_t *r, uint32_t lo, uint32_t hi)
{
#ifdef M17RX_NOPRIOR
    (void)r; (void)lo; (void)hi; return 0;      /* tylko do testu mutacyjnego */
#endif
    float (*const keep_h_p)[2][HH] = &r->scr.try_priors_keep_h_654; float keep_s = r->sig2; int keep_d = r->dly;
    memcpy((*keep_h_p), r->h, sizeof (*keep_h_p));
    float (*const known_p)[PRE_TRAIN + 192] = &r->scr.try_priors_known_656;
    memset((*known_p), 0, sizeof (*known_p));
    for (int k = -PRE_TRAIN; k < 0; k++) (*known_p)[k + PRE_TRAIN] = (k & 1) ? -3.0f : 3.0f;
    for (int k = 0; k < 8; k++) (*known_p)[k + PRE_TRAIN] = (float)SYNC_LSF_SYM[k];
    /* wlasny model radia probowany najpierw; gdy nie znajdzie LSF -- modele pozyczone (tylko do
       zastapienia wlasnego, gdy ten nie pasuje do toru). Zmierzone 2026-12-10: nagranie radia 09:44
       21 ramek (sam wlasny 18, same pozyczone 0); przechwyt 23:38 z wlasnym tracil LSF, tu nie. */
    int own = r->have_chan;
    int np = own ? 1 + M17RX_NPRIOR : M17RX_NPRIOR;

#ifndef NTAU
#define NTAU 9
#endif
    static const float taus0[9] = {0.0f, 0.5f, -0.5f, 0.25f, -0.25f, 0.125f, -0.125f, 0.375f, -0.375f};
    float taus[10]; int nt = 0;
#ifndef M17RX_NO_PRETAU
    if (r->p_have && own) { memcpy(r->h, (*keep_h_p), sizeof (*keep_h_p)); taus[nt++] = pre_tau(r); r->st.pretau++; }   /* najpierw z fazy preambuly */
#ifdef M17RX_DEBUG
    if (nt) { extern int printf(const char *, ...); printf("PRETAU %.3f\n", taus[0]); }
#endif
#endif
    for (int i = 0; i < NTAU; i++) taus[nt++] = taus0[i];
    int tries = 0;
    for (int pt = 0; pt < np * nt; pt++) {
        int p = own ? pt / nt - 1 : pt / nt;         /* p < 0: wlasny model */
        if (p >= 0 && pt % nt == 0 && nt > NTAU) { pt++; }   /* modele pozyczone: bez szacunku z preambuly */
        if (r->cold_lim && tries >= r->cold_lim) break;
        tries++;
        POLL(r);
        h_shift(r, p < 0 ? &(*keep_h_p)[0][0] : m17rx_prior[p], taus[pt % nt]);
        set_dly(r);
        float (*const w_p)[M17RX_NFF + NFBM] = &r->scr.try_priors_w_688; float (*const le_p)[M17RX_NFF + NFBM] = &r->scr.try_priors_le_688;
        int le_ready = 0;
        double s2 = p < 0 ? (r->sig2 > 0.01f ? r->sig2 : 0.01f) : 0.1;
        if (design_eq(r, s2, NFBM, (*w_p)) || design_eq(r, s2, 0, (*le_p))) continue;
        const int o = r->dly + D;
        /* polozenie: korelacja wyjscia korektora liniowego z 32 symbolami preambuly + slowem LSF,
           liczona w kazdej probce okna (RLS-owa ocena z cold_search w torach ostrych
           wskazywala miejsca 7-20 probek obok - zmierzone) */
        uint32_t bc[4] = {0}; float bs[4] = {-2, -2, -2, -2};
        for (uint32_t c = lo; c <= hi; c++) {
            if ((c & 15) == 0) POLL(r);
            float corr = 0.0f, e = 0.0f;
            for (int k = -32; k < 8; k++) {
                uint32_t cc = c + 2 * k - 14;
                float y = 0.0f;
                for (int j = 0; j < M17RX_NFF; j++) y += (*le_p)[j] * r->x[(cc + (uint32_t)(o - j)) & MASK];
                float s = (k < 0) ? ((k & 1) ? -3.0f : 3.0f) : (float)SYNC_LSF_SYM[k];
                corr += s * y; e += y * y;
            }
            float sc = corr / m_sqrtf(e * 360.0f + 1e-20f);
            for (int i = 0; i < 4; i++) if (sc > bs[i]) {
                for (int j = 3; j > i; j--) { bs[j] = bs[j - 1]; bc[j] = bc[j - 1]; }
                bs[i] = sc; bc[i] = c; break;
            }
        }
#ifdef M17RX_DEBUG
        { extern int printf(const char *, ...); printf("PRIOR %d:", p); for (int i = 0; i < 4; i++) { printf(" %u(%.2f)", (unsigned)bc[i], bs[i]); } printf("\n"); }
#endif
        /* Preambula jest okresowa (4 probki), wiec korelacja wskazuje polozenie z niepewnoscia
           kilku probek (nagranie 2026-12-09 nr 2: 206716 zamiast 206724). Najlepszy kandydat:
           probujemy +-10 probek, rozstrzyga CRC LSF. */
        for (int i = 0; i < 4 + 20; i++) {
            int base_i = (i < 4) ? i : 0;
            if (bs[base_i] < 0.5f) break;
            int off = (i < 4) ? 0 : ((i - 4) / 2 + 1) * ((i & 1) ? -1 : 1);
            uint32_t c0 = bc[base_i] + (uint32_t)off;
            POLL(r);
            float g = frame_gain(r, c0), soft[SYM_PER_PLD];
            dec_t d;
            eq_model_run(r, c0, g, (*w_p), NFBM, (*known_p), soft);
            decode(0, soft, &d);
            if (!d.ok) {
                /* dlugi korektor liniowy: na nagraniu nr 2 DFE nie dekodowal LSF nawet z modelem
                   dopasowanym do tego nagrania, liniowy tak (zmierzone: CRC poprawne) */
                if (!le_ready) { le_ready = !design_le(r, 0.05); r->le_gen = 0; }
                if (le_ready) { le_run(r, c0, g, soft); decode(0, soft, &d); }
                /* Model pozyczony nie dosc dokladny (inne nadanie = inna faza i poziom): odczyt
                   z bledami -> ponowne kodowanie -> model toru dopasowany do TEJ ramki -> znow
                   odczyt. Nagranie nr 2: model z nagrania nr 1 nie dekodowal, wlasny tak. */
                for (int rf = 0; rf < 2 && !d.ok && i < 6 && le_ready; rf++) {
                    int8_t syf[192];
                    reencode(0, &d, syf);
                    int hc = r->have_chan; float hs2 = r->sig2;
                    r->have_chan = 0;
                    chan_update(r, c0, g, syf);
                    r->have_chan = hc;
                    if (r->sig2 > 1.0f) { r->sig2 = hs2; break; }   /* dopasowanie bez sensu */
                    if (design_le(r, 0.05)) break;
                    le_run(r, c0, g, soft);
                    decode(0, soft, &d);
                    r->st.refit++;
                }
            }
            if (!d.ok && !own && i == 4 + 19 && bs[0] > 0.9f) {   /* po probach przesuniec */
                c0 = bc[0];
                /* model pozyczony nie pasuje dosc dokladnie: korektor z niego jako punkt startu
                   uczenia na preambule + decyzjach + powtornym kodowaniu (jak start na zimno) */
                float wl[M17RX_NW];                 /* krotki DFE (RLS) z tego samego modelu */
                if (design_eq(r, 0.1, M17RX_NFB, wl)) continue;
                memcpy(r->w0_hint, wl, sizeof wl);
                r->use_hint = 1;
                r->have_chan = 0;
                int ok = process_frame(r, c0, 0);
                r->use_hint = 0;
                if (ok) { r->st.prior_ok++; return 1; }
                continue;
            }
            if (!d.ok) continue;
            int8_t sy[192];
            reencode(0, &d, sy);

            { float cal[M17RX_NCAL];
              if (p < 0) { memcpy(cal, (*keep_h_p), sizeof (*keep_h_p)); cal[2 * HH] = keep_s; r->dly = keep_d; }
              else { memcpy(cal, r->h, sizeof r->h); cal[2 * HH] = m17rx_prior[p][2 * HH]; }  /* przesuniety */
              m17rx_set_cal(r, cal); }
            chan_update(r, c0, g, sy);
            for (int q = 0; q < NFBM; q++) r->hist[q] = (float)sy[191 - q];
            r->hist_ok = 1; r->hist_c = c0;
            r->have_cal = 1;
            r->locked = 1; r->misses = 0; r->last_sync = c0; r->prov = 0;
            r->st.lsf_ok++; r->st.prior_ok++;
            r->lsf_known = 1; lsf_store(r, &d.lsf); r->fn_valid = 1; r->next_fn = 0;
            emit_lsf(r, M17RX_EV_LSF, &d.lsf, 1);
            return 1;
        }
    }
    memcpy(r->h, (*keep_h_p), sizeof (*keep_h_p)); r->sig2 = keep_s; r->dly = keep_d;
    return 0;
}

/* Zimny start (brak kalibracji): wykryto koniec preambuly (ton 2400 Hz). Polozenia LSF nie da sie
   wyznaczyc z korelacji, bo nieznany tor znieksztalca slowo synchr. — wiec sprawdzamy kazda
   probke w oknie, sortujemy po bledzie uczenia i dekodujemy najlepsze; rozstrzyga CRC LSF. */
static void cold_search(m17rx_t *r, uint32_t lo, uint32_t hi)
{
    if (try_priors(r, lo, hi)) { r->st.cold++; r->st.cold_ok++; return; }
    if (r->have_chan) return;                    /* z wlasnym modelem nie ma "na zimno" */
    uint32_t bc[6]; float bs[6]; int nb = 0;
    for (uint32_t c = lo; c <= hi; c++) {
        if ((c & 15) == 0) POLL(r);
        float g = frame_gain(r, c);
        float s = cold_score(r, c, g);
        int pos = nb;
        while (pos > 0 && s < bs[pos - 1]) pos--;
        if (pos < 6) {
            for (int i = (nb < 6 ? nb : 5); i > pos; i--) { bc[i] = bc[i - 1]; bs[i] = bs[i - 1]; }
            bc[pos] = c; bs[pos] = s; if (nb < 6) nb++;
        }
    }
    r->st.cold++;
#ifdef M17RX_DEBUG
    { extern int printf(const char *, ...); printf("COLD lo=%u hi=%u best:", (unsigned)lo, (unsigned)hi);
      for (int i = 0; i < nb; i++) { printf(" %u(%.3f)", (unsigned)bc[i], bs[i]); }
      printf("\n"); }
#endif
    for (int i = 0; i < nb; i++) {
        r->st.syncs++;
        if (process_frame(r, bc[i], 0)) { r->st.cold_ok++; return; }
    }

    if (nb) {
        float g = frame_gain(r, bc[0]);
        (void)cold_score(r, bc[0], g);                 /* korektor z preambuly dla najlepszego */
        float (*const known_p)[PRE_TRAIN + 192] = &r->scr.cold_search_known_823;
        memset((*known_p), 0, sizeof (*known_p));
        for (int k = -PRE_TRAIN; k < 0; k++) (*known_p)[k + PRE_TRAIN] = (k & 1) ? -3.0f : 3.0f;
        for (int k = 0; k < 8; k++) (*known_p)[k + PRE_TRAIN] = (float)SYNC_LSF_SYM[k];
        eq_run(r, bc[0], g, 0, (*known_p), 1, 0);         /* dalej na decyzjach przez LSF */
        r->prov = 1; r->locked = 1; r->misses = 0; r->last_sync = bc[0];
        r->st.prov++;
    }
}

static void fix_lich(const m17rx_t *r, int type, dec_t *d)
{
    if (type != 1 || !r->lsf_known) return;
    lsf_t l;
    memcpy(l.dst, r->lsfb, 6); memcpy(l.src, r->lsfb + 6, 6); memcpy(l.type, r->lsfb + 12, 2);
    memcpy(l.meta, r->lsfb + 14, 14); memcpy(l.crc, r->lsfb + 28, 2);
    uint8_t cnt = (uint8_t)((d->fn & 0x7FFFu) % 6u), l6[6];
    if (d->lich_cnt <= 5 && d->lich_cnt != cnt) return;   /* LICH odczytany i inny: zostaw */
    if (extract_LICH(l6, cnt, &l)) return;
    memcpy(d->lich, l6, 5);
    d->lich_cnt = cnt;
}

/* Przyjecie ramki strumienia: (a) LICH odczytany i maly blad Viterbiego, albo (b) numer ramki
   pasuje do kolejnosci (16 bitow: przypadkowe trafienie w okno 9 numerow ~1/7000), albo
   (c) dwie kolejne ramki 40 ms od siebie z kolejnymi numerami. */
static void ph_add(m17rx_t *r, uint32_t c0, uint16_t fn)
{
    uint32_t i = r->ph_w++ & 7u; r->ph_c[i] = c0; r->ph_fn[i] = fn;
}

static int ft_stride = 2;
static double ft_resid(const m17rx_t *r, uint32_t c0, float g, const int8_t *sy)
{
    uint32_t base = c0 - 14; double res = 0.0;
#ifndef FT_STRIDE
#define FT_STRIDE 2      /* 3: przechwyt 2142_2 39 -> 6 ramek */
#endif
    const int st = ft_stride;
    for (int n = HMAX + 1; n <= 2 * 191 + HMIN; n += st) {
        if ((n & 31) < st) GPOLL();
        double e = g * r->x[(base + (uint32_t)n) & MASK];
        for (int d = HMIN + ((n - HMIN) & 1); d <= HMAX; d += 2) e -= h_at(r, d) * sy[(n - d) / 2];
        res += e * e;
    }
    return res;
}
static int fine_time(m17rx_t *r, uint32_t c0, float g, int type, const dec_t *d)
{
    float (*const hk_p)[2][HH] = &r->scr.fine_time_hk_880;
    int8_t sy[192];
    reencode(type, d, sy);
    memcpy((*hk_p), r->h, sizeof (*hk_p));
    double r0 = ft_resid(r, c0, g, sy), rb = r0; float tb = 0.0f;
    /* zgrubnie co 0,2 (4 przesuniecia), potem +-0,1 wokol najlepszego: 6 zamiast 10 */
    static const float coarse[4] = {-0.4f, -0.2f, 0.2f, 0.4f};
    for (int k = 0; k < 4; k++) {
        h_shift(r, &(*hk_p)[0][0], coarse[k]);
        double rr = ft_resid(r, c0, g, sy);
        if (rr < rb) { rb = rr; tb = coarse[k]; }
    }
    { float c = tb;
      for (int k = -1; k <= 1; k += 2) {
          float t = c + 0.1f * (float)k;
          if (t < -0.55f || t > 0.55f) continue;
          h_shift(r, &(*hk_p)[0][0], t);
          double rr = ft_resid(r, c0, g, sy);
          if (rr < rb) { rb = rr; tb = t; }
      } }
#ifndef FT_GAIN
#define FT_GAIN 0.8
#endif
    if (tb != 0.0f && rb < FT_GAIN * r0) { h_shift(r, &(*hk_p)[0][0], tb); set_dly(r); r->chan_gen++; r->st.ftime++; return 1; }
    memcpy(r->h, (*hk_p), sizeof (*hk_p));
    return 0;
}

static int frame_ok(m17rx_t *r, int type, const dec_t *d, uint32_t c0)
{
    if (type == 0) return d->ok;
    uint16_t fn = d->fn & 0x7FFFu;
    if (r->fn_valid) {
        uint16_t df = (uint16_t)(fn - r->next_fn);
        if (df <= 8 && d->errs < 60.0f) return 1;
    }
    if (r->pfn_c && c0 - r->pfn_c + 3 >= FRAME_SPAN && c0 - r->pfn_c <= FRAME_SPAN + 3
        && fn == (uint16_t)(r->pfn + 1) && d->errs < 60.0f) return 1;
#ifndef M17RX_NO_PHIST

    if (d->errs < 60.0f)
        for (int i = 0; i < 8; i++) {
            uint32_t dc = c0 - r->ph_c[i];
            if (r->ph_c[i] && dc + 3 >= FRAME_SPAN && dc <= FRAME_SPAN + 3 && fn == (uint16_t)(r->ph_fn[i] + 1)) return 1;
        }
#endif
    return 0;
}

static void lsf_store(m17rx_t *r, const lsf_t *l)
{
    memcpy(r->lsfb, l->dst, 6); memcpy(r->lsfb + 6, l->src, 6); memcpy(r->lsfb + 12, l->type, 2);
    memcpy(r->lsfb + 14, l->meta, 14); memcpy(r->lsfb + 28, l->crc, 2);
}

/* --- obrobka jednej ramki -------------------------------------------------------------- */
static int process_frame(m17rx_t *r, uint32_t c0, int type)
{
    /* poziom: RMS probek ramki -> skala symboli (+-3: srednia kwadratow 5) */
    double acc = 0.0;
    uint32_t a = c0 - 14 - D, b = c0 - 14 + 2 * 191 + D;
    for (uint32_t i = a; i <= b; i++) { float v = r->x[i & MASK]; acc += (double)v * v; }
    float g = (float)m_sqrt(5.0 / (acc / (double)(b - a + 1) + 1e-12));

    /* duze tablice statyczne: stos funkcji z karty ma 8 KB, a process_frame bywa wolane
       z try_priors/cold_search (nie wspolbiezne - jedno zadanie) */
    float (*const known_p)[PRE_TRAIN + 192] = &r->scr.process_frame_known_948;
    memset((*known_p), 0, sizeof (*known_p));
    for (int k = 0; k < 8; k++) (*known_p)[k + PRE_TRAIN] = (float)(type == 0 ? SYNC_LSF_SYM[k] : -SYNC_LSF_SYM[k]);
    int k0 = 0;
    /* LSF: preambula przed nim jest znana -- korektor z modelu odejmuje jej ogon */
    if (type == 0 && r->have_chan)
        for (int k = -PRE_TRAIN; k < 0; k++) (*known_p)[k + PRE_TRAIN] = (k & 1) ? -3.0f : 3.0f;
    /* Ramka strumienia tuz po poprzedniej (40 ms): jej ostatnie symbole jako znane "przed ramka".
       Ogon toru prawdziwego radia siega ~45 symboli, wiec bez tego pierwsze symbole ramki
       dostawaly nieodjety ogon i decyzje sie sypaly (zmierzone: SER 40-80/184 przy LSF bez bledu). */
    if (type == 1 && r->have_chan && r->hist_ok) {
        uint32_t dd = c0 - r->hist_c;
        if (dd + 3 >= FRAME_SPAN && dd <= FRAME_SPAN + 3)
            for (int i = 0; i < NFBM; i++) (*known_p)[PRE_TRAIN - 1 - i] = r->hist[i];
    }
    /* na zimno, przed LSF: preambula (+3,-3,...; symbol -1 = -3) — jesli jest jeszcze w pierscieniu */
    if (type == 0 && !r->have_cal && r->nx > (uint32_t)(FRAME_SPAN + 2 * PRE_TRAIN + 64)
        && c0 - 14 - 2 * PRE_TRAIN - D + M17RX_BUF > r->nx) {
        for (int k = -PRE_TRAIN; k < 0; k++) (*known_p)[k + PRE_TRAIN] = (k & 1) ? -3.0f : 3.0f;
        k0 = -PRE_TRAIN;
    }

    float w0[M17RX_NW];
    float p0 = r->have_cal ? P_TRACK : 100.0f;

    int carry = (!r->have_cal && r->prov);
    if (r->have_cal) memcpy(w0, r->wcal, sizeof w0);
    else if (carry) memcpy(w0, r->w, sizeof w0);
    else if (r->use_hint) { memcpy(w0, r->w0_hint, sizeof w0); p0 = 1.0f; }
    else { memset(w0, 0, sizeof w0); w0[D] = 1.0f; }

    float soft[SYM_PER_PLD];
    dec_t d;
    int it = 1, good = 0;
    if (r->have_chan) {
        /* Z modelem toru: korektor wyliczony dla biezacego szumu; gdy ramka nie przejdzie,
           probujemy kilku zalozen o szumie i sasiednich probek (sledzenie jest stale, bez RLS). */
        static const float sfac[4] = {1.0f, 3.0f, 0.33f, 10.0f};
        static const int offs[5] = {0, -1, 1, -2, 2};
        float best_e = 1e9f;
        uint32_t cb = c0;
        double s2le = (r->sig2 > 0.01f ? r->sig2 : 0.01f) * 3.0;
        uint16_t le_fn = 0; int le_have = 0;

        const int n1 = r->lean ? 1 : 3, n2 = r->lean ? 0 : 5;
        for (int o = 0; o < n1 && !good; o++) {
            uint32_t c1 = c0 + (uint32_t)offs[o];
            float s1[SYM_PER_PLD]; dec_t d1;
            POLL(r);
            if (r->le_s2 != (float)s2le || r->le_dly != r->dly || r->le_gen != r->chan_gen) {
                if (design_le(r, s2le)) break;
                POLL(r);
                r->le_s2 = (float)s2le; r->le_dly = r->dly; r->le_gen = r->chan_gen;
            }
            le_run(r, c1, g, s1);
            decode(type, s1, &d1);
            if (o == 0 && type == 1) { le_fn = d1.fn & 0x7FFFu; le_have = 1; }
            fix_lich(r, type, &d1);
#ifdef M17RX_DEBUG
            { extern int printf(const char *, ...); printf("LE c=%u fn=%u errs=%.1f cnt=%u\n", (unsigned)c1, d1.fn, d1.errs, d1.lich_cnt); }
#endif
            d1.ok = frame_ok(r, type, &d1, c1);
            if (d1.ok || d1.errs < best_e) { best_e = d1.errs; d = d1; cb = c1; memcpy(soft, s1, sizeof soft); good = d1.ok; it = 1; }
            /* drugie przejscie: odczyt zakodowany z powrotem (z LICH odtworzonym ze znanego LSF)
               jako przeszle symbole dla DFE -- sprzezenie z poprawionych bitow, bez lawiny */
            POLL(r);
#ifndef LE_SKIP2
#define LE_SKIP2 12.0f
#endif
            if (!(d1.ok && d1.errs < LE_SKIP2))
            {
                int8_t sy[192];
                reencode(type, &d1, sy);
                float (*const kn2_p)[PRE_TRAIN + 192] = &r->scr.process_frame_kn2_1025;
                memcpy((*kn2_p), (*known_p), sizeof (*kn2_p));
                for (int k = 8; k < 192; k++) (*kn2_p)[k + PRE_TRAIN] = (float)sy[k];
                float (*const w2_p)[M17RX_NFF + NFBM] = &r->scr.process_frame_w2_1028;
                if (!design_eq_c(r, (r->sig2 > 0.01f ? r->sig2 : 0.01f), NFBM, (*w2_p))) {
                    POLL(r);
                    eq_model_run(r, c1, g, (*w2_p), NFBM, (*kn2_p), s1);
                    decode(type, s1, &d1);
                    POLL(r);
                    fix_lich(r, type, &d1);
                    d1.ok = frame_ok(r, type, &d1, c1);
                    if ((d1.ok && !good) || (d1.ok == good && d1.errs < best_e)) {
                        best_e = d1.errs; d = d1; cb = c1; memcpy(soft, s1, sizeof soft); good = d1.ok; it = 2;
                    }
                }
            }
        }
        for (int o = 0; o < n2 && !good; o++) {
            for (int s = 0; s < 4 && !good; s++) {
                if (o > 0 && s > 0) break;           /* przesuniecie tylko z biezacym szumem */
                float (*const w_p)[M17RX_NFF + NFBM] = &r->scr.process_frame_w_1045;
                float s1[SYM_PER_PLD]; dec_t d1;
                double s2 = (r->sig2 > 0.01f ? r->sig2 : 0.01f) * sfac[s];
                POLL(r);
                if (design_eq_c(r, s2, NFBM, (*w_p))) continue;
                uint32_t c1 = c0 + (uint32_t)offs[o];
                POLL(r);
                eq_model_run(r, c1, g, (*w_p), NFBM, (*known_p), s1);
                POLL(r);
                decode(type, s1, &d1);
                fix_lich(r, type, &d1);
                d1.ok = frame_ok(r, type, &d1, c1);
                if (d1.ok || d1.errs < best_e) {
                    best_e = d1.errs; d = d1; cb = c1; memcpy(soft, s1, sizeof soft);
                    good = d1.ok; it = 1 + o * 4 + s;
                    if (good && o) r->st.realign++;
                }
            }
        }
#ifndef M17RX_NO_FTIME
        /* kandydat w rytmie 40 ms od poprzedniego (+-2 probki) = to naprawde strumien, nawet gdy zadna ramka nie przechodzi
           (zla faza od pierwszej ramki, bez LSF i bez skoku) -- jedna proba (symulator FM-D, wejscie od srodka nadania) */
        if (type == 1 && !good && r->pc_ok) {
            uint32_t dc = c0 - r->pc_c, rem = dc % FRAME_SPAN;
            if (dc && dc <= 4u * FRAME_SPAN && (rem <= 2u || rem >= FRAME_SPAN - 2u) && !r->ft_budget && (!r->ft_cool || !FT_RCOOL)) r->ft_budget = 1;
        }
        if (type == 1) { r->pc_c = c0; r->pc_ok = 1; }
        /* kiedy: ramka przyjeta, ale z wysoka metryka (co 4. taka -- koszt ~ jak design_le), albo z budzetu po skoku
           polozenia / LSF (tez ramki nieprzyjete) */
        if (r->ft_cool) r->ft_cool--;
#ifndef FT_BAD
#define FT_BAD 1
#endif
#ifndef FT_EB
#define FT_EB 20.0f      /* czyste nadanie (e_base < 20): braki poprawia proba +-0,6 nizej, bez okresowego ft */
#endif
#ifndef FT_LEAN
#define FT_LEAN 0        /* 1 (ft z budzetu takze w lean): w modelu K=120 zapadania 8/8 */
#endif
#ifndef FT_KEEP
#define FT_KEEP 3.0f
#endif
        /* lean: tylko z budzetu (LSF, skok, rytm 40 ms) -- bez tego zla faza w zaleglosci nie wychodzila nigdy (model) */
        if (type == 1 && (!good || best_e > RT_ERR) && ((r->ft_budget > 0 && (good || FT_BAD) && (!r->lean || FT_LEAN)) || (!r->lean && good && !r->ft_cool && r->e_base >= FT_EB))) {
            ft_stride = r->ft_hot > 0 ? FT_STRIDE_B : FT_STRIDE;
            if (r->ft_hot > 0) r->ft_hot--;
            if (r->ft_budget > 0) r->ft_budget--;
            r->ft_cool = 4;
            float (*const hs_p)[2][HH] = &r->scr.process_frame_hs_1093;
            int dk = r->dly;
            memcpy((*hs_p), r->h, sizeof (*hs_p));
            if (fine_time(r, cb, g, type, &d)) {
                float (*const w_p)[M17RX_NFF + NFBM] = &r->scr.process_frame_w_1097;
                float s1[SYM_PER_PLD]; dec_t d1; int keep = 0;
                if (!design_eq_c(r, (r->sig2 > 0.01f ? r->sig2 : 0.01f), NFBM, (*w_p))) {
                    POLL(r);
                    eq_model_run(r, cb, g, (*w_p), NFBM, (*known_p), s1);
                    POLL(r);
                    decode(type, s1, &d1);
                    fix_lich(r, type, &d1);
                    d1.ok = frame_ok(r, type, &d1, cb);
                    if (d1.errs < best_e - FT_KEEP) {                 /* model lepiej pasuje (metryka nizej) */
                        keep = 1;
                        if (d1.ok) { best_e = d1.errs; d = d1; memcpy(soft, s1, sizeof soft); good = 1; it = 3; }
                    }
                }
                if (keep) r->ft_cool = 0;
                else { memcpy(r->h, (*hs_p), sizeof (*hs_p)); r->dly = dk; r->chan_gen++; r->st.ftime--; }   /* bez poprawy: model wraca */
            }
        }
#endif
#ifndef M17RX_NO_RETIME

        /* tylko gdy dotad bylo czysto (srednia metryka < 20): w FM metryka ~40 jest norma i przesuwanie psulo model
           (nagranie 3: 120 -> 68 ramek bez tego warunku) */
        /* lean: tylko +-0,6 probki (brak 48 probek 8 kHz) -- bez tego po braku model zostawal przesuniety, kazda ramka
           miala metryke ~45 i byla wyciszana do konca nadania (model czasu rzeczywistego: mut404 z 716 dobrych) */

        if (type == 1 && r->ref_ok) {
            uint32_t dd = (c0 - r->ref_c) % FRAME_SPAN;
            if (c0 - r->ref_c < 50u * FRAME_SPAN && dd > 2u && dd < FRAME_SPAN - 2u) { r->rt_budget = 8; r->ft_budget = 4; r->ft_hot = 4; }
        }
        if (type == 1 && (r->e_base < 20.0f || r->rt_budget > 0) && (!good || best_e > RT_ERR)) {
            if (r->rt_budget > 0) r->rt_budget--;
            static const float tsh[6] = {0.6f, -0.6f, 0.3f, -0.3f, 0.9f, -0.9f};
            float (*const hk_p)[2][HH] = &r->scr.process_frame_hk_1135; float (*const hb_p)[2][HH] = &r->scr.process_frame_hb_1135; int dk = r->dly, db = -1000; float eb = good ? best_e - 8.0f : 1e9f;
            memcpy((*hk_p), r->h, sizeof (*hk_p));
            for (int k = 0; k < (r->lean ? 2 : 6); k++) {
                POLL(r);
                h_shift(r, &(*hk_p)[0][0], tsh[k]); set_dly(r);
                float (*const w_p)[M17RX_NFF + NFBM] = &r->scr.process_frame_w_1140;
                if (design_eq(r, (r->sig2 > 0.01f ? r->sig2 : 0.01f), NFBM, (*w_p))) continue;
                float s1[SYM_PER_PLD]; dec_t d1;
                POLL(r);
                eq_model_run(r, cb, g, (*w_p), NFBM, (*known_p), s1);   /* polozenie po probach powyzej */
                POLL(r);
                decode(type, s1, &d1);
                fix_lich(r, type, &d1);
                d1.ok = frame_ok(r, type, &d1, cb);
#ifdef M17RX_DEBUG
                { extern int printf(const char *, ...); printf("RT k=%d tau=%.1f ok=%d errs=%.1f eb=%.1f\n", k, tsh[k], d1.ok, d1.errs, eb); }
#endif
                if (d1.ok && d1.errs < eb) { eb = d1.errs; d = d1; memcpy(soft, s1, sizeof soft); memcpy((*hb_p), r->h, sizeof (*hb_p)); db = r->dly; }
            }
            if (db != -1000) { memcpy(r->h, (*hb_p), sizeof (*hb_p)); r->dly = db; good = 1; best_e = eb; it = 4; r->st.retime++; r->chan_gen++; }
            else { memcpy(r->h, (*hk_p), sizeof (*hk_p)); r->dly = dk; }
        }
#endif
        c0 = cb;
        if (it > 4) it = 4;
        if (le_have) { r->pfn = le_fn; r->pfn_c = c0; r->pfn_set = 1; ph_add(r, c0, le_fn); }
        goto decided;
    }
    if (!carry) eq_reset(r, w0, p0);
    if (k0 < 0) eq_run_to(r, c0, g, k0, 8, (*known_p), 1, 0);   /* dodatkowy przebieg po preambule */
    eq_run(r, c0, g, k0, (*known_p), 1, soft);
    if (carry || !r->have_cal) { memcpy(r->wdd, r->w, sizeof r->wdd); memcpy(r->Pdd, r->P, sizeof r->Pdd); }
    decode(type, soft, &d);
    fix_lich(r, type, &d);
    good = d.ok = frame_ok(r, type, &d, c0);
    /* Z kalibracja: korektor zna polozenie symbolu co do probki. Jesli wyszukiwanie wskazalo
       sasiednia probke, nauczony korektor nie pasuje, a sledzenie (P_TRACK) jest za wolne,
       zeby to nadrobic — wiec sprawdzamy +-1, +-2 probki i zostajemy przy tej, ktora przeszla
       (zmierzone: tor typowy z kalibracja, 20 dB, 10/25 ramek bez tej proby). */
    if (0) {
        static const int offs[4] = {-1, 1, -2, 2};
        for (int o = 0; o < 4 && !good; o++) {
            uint32_t c1 = c0 + (uint32_t)offs[o];
            float s1[SYM_PER_PLD]; dec_t d1;
            eq_reset(r, w0, p0);
            eq_run(r, c1, g, 0, (*known_p), 1, s1);
            decode(type, s1, &d1);
            if (d1.ok) { good = 1; d = d1; c0 = c1; memcpy(soft, s1, sizeof soft); r->st.realign++; }
        }
    }
#ifdef M17RX_DEBUG
    if (!good && r->locked) { extern int printf(const char *, ...); printf("SOFT"); for (int k = 0; k < 184; k++) printf(" %.2f", soft[k]); printf("\n"); }
#endif
    /* Uczenie na ramce potwierdzonej (albo — gdy nie przeszla — na jej najlepszym odczycie,
       do 3 razy): zakoduj z powrotem, naucz korektor na znanych symbolach, zdekoduj jeszcze raz. */
    for (it = 1; it <= 3; it++) {
        if (good && it > 1) break;
        int8_t sy[192];
        reencode(type, &d, sy);
        float (*const kn_p)[PRE_TRAIN + 192] = &r->scr.process_frame_kn_1194;
        memcpy((*kn_p), (*known_p), sizeof (*kn_p));
        for (int k = 0; k < 192; k++) (*kn_p)[k + PRE_TRAIN] = (float)sy[k];
        float (*const scratch_p)[SYM_PER_PLD] = &r->scr.process_frame_scratch_1197;
        eq_reset(r, w0, p0);
        r->noisy = 1;
        eq_run(r, c0, g, k0, (*kn_p), 1, (*scratch_p));        /* uczenie: wszystkie symbole znane */
        eq_run(r, c0, g, 0, (*kn_p), 1, (*scratch_p));         /* drugi przebieg (zbieznosc RLS) */
        r->noisy = 0;
        float wt[M17RX_NW];
        memcpy(wt, r->w, sizeof wt);
        if (good) {                                  /* potwierdzona: to jest nowa kalibracja */
            memcpy(r->wcal, wt, sizeof wt);
            r->have_cal = 1;
            r->st.trained++;
            break;
        }
        eq_reset(r, wt, P_TRACK);                    /* odczyt nauczonym korektorem, decyzje */
        eq_run(r, c0, g, 0, (*known_p), 1, soft);
        dec_t d2;
        decode(type, soft, &d2);
        fix_lich(r, type, &d2);
        d2.ok = frame_ok(r, type, &d2, c0);
        if (d2.ok || d2.errs < d.errs) d = d2;
        if (d2.ok) { good = 1; memcpy(r->wcal, wt, sizeof wt); r->have_cal = 1; r->st.trained++; it++; break; }
    }
    if (it > 4) it = 4;
decided:

#ifdef M17RX_DEBUG
    { int8_t sy2[192]; reencode(type, &d, sy2); float ms = 0; int se = 0;
      for (int k = 0; k < 184; k++) { float df = soft[k] - sy2[k + 8]; ms += df * df; se += (slice4(soft[k]) != sy2[k + 8]); }
      extern int printf(const char *, ...); printf("MSE %.3f SER %d/184 ", ms / 184, se); }
    { extern int printf(const char *, ...); printf("DBG c0=%u typ=%d g=%.3f ok=%d errs=%.1f it=%d have_cal=%d locked=%d fn=%u s0=%.2f %.2f %.2f %.2f\n", (unsigned)c0, type, g, good, d.errs, it, r->have_cal, r->locked, (unsigned)(d.fn & 0x7FFFu), soft[0], soft[1], soft[2], soft[3]); }
#endif
    /* srednia tylko z czystych ramek: ramki z brakiem dzwieku nie podnosza jej ponad prog i nie zamykaja bramki */
    if (type == 1 && good && d.errs < RT_ERR) r->e_base += 0.25f * (d.errs - r->e_base);
#ifdef M17RX_DEBUG
    { extern int printf(const char *, ...); printf("EBASE %.1f\n", r->e_base); }
#endif
    if (type == 1 && !r->pfn_set) { r->pfn = d.fn & 0x7FFFu; r->pfn_c = c0; ph_add(r, c0, d.fn & 0x7FFFu); }
    r->pfn_set = 0;
    if (good && type == 1) { r->next_fn = (uint16_t)((d.fn & 0x7FFFu) + 1u); r->fn_valid = 1; }
    if (r->have_chan) {                           /* historia dla nastepnej ramki */
        int8_t sy[192];
        if (good) reencode(type, &d, sy);
        for (int i = 0; i < NFBM; i++) r->hist[i] = good ? (float)sy[191 - i] : slice4(soft[183 - i]);
        r->hist_ok = 1; r->hist_c = c0;
    }

    if (type == 1 && r->have_chan) {
        if (good) r->bad_run = 0;
        else if (++r->bad_run >= 25 && r->have_good) {
            r->bad_run = 0;
            float cal[M17RX_NCAL];
            memcpy(cal, r->h_good, sizeof r->h_good); cal[2 * HH] = r->sig2_good;
            float keep_e = r->e_base;
            m17rx_set_cal(r, cal);
            r->e_base = keep_e > 30.0f ? keep_e : 30.0f;
            r->ft_budget = 4; r->rt_budget = 8; r->st.restore++;
        }
    }
    if (good && type == 1 && d.errs < CH_ERR && r->have_chan) { memcpy(r->h_good, r->h, sizeof r->h_good); r->sig2_good = r->sig2; r->have_good = 1; }
    if (!good) {
        if (type == 0) r->st.lsf_bad++; else r->st.str_bad++;
        if (!r->have_cal) { memcpy(r->w, r->wdd, sizeof r->w); memcpy(r->P, r->Pdd, sizeof r->P); }
        if (r->locked) {
            r->last_sync = c0;                       /* koło zamachowe: następna ramka 40 ms dalej */
            if (++r->misses >= (r->prov ? PROV_MISSES : 2)) lost(r);
        }
        return 0;
    }
    r->locked = 1; r->misses = 0; r->last_sync = c0; r->prov = 0;
    if (type == 1) { r->ref_c = c0; r->ref_ok = 1; }
    /* potwierdzone ramki poprawiaja model toru (to jest kalibracja na karte); tor radia sie
       nie zmienia, wiec po kilku pierwszych wystarczy co CH_EVERY-ta (koszt procesora) */
    /* ramka strumienia nie ma CRC: do modelu tylko te z mala liczba poprawek (zle zdekodowana
       ramka uczylaby model na blednych symbolach) */
    if ((type == 0 || d.errs < CH_ERR) && (r->nfit < 4 || (r->nfit % (r->e_base < CH_CLEAN_EB ? CH_EVERY_CLEAN : CH_EVERY)) == 0 || !r->have_chan)) {
        int8_t sy[192];
        reencode(type, &d, sy);
        chan_update(r, c0, g, sy);
        r->have_cal = 1;
    }
    r->nfit++;
    if (type == 0) {
        r->st.lsf_ok++;
        r->lsf_known = 1; r->ft_budget = 4; r->ft_hot = 4; lsf_store(r, &d.lsf); r->fn_valid = 1; r->next_fn = 0;
        emit_lsf(r, M17RX_EV_LSF, &d.lsf, it);
        return 1;
    }
    r->st.str_ok++;
    m17rx_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = M17RX_EV_STREAM;
    ev.fn = d.fn; ev.lich_cnt = d.lich_cnt; ev.errs = d.errs; ev.iters = it;
    ev.pos = c0;
    memcpy(ev.data, d.data, 16);
    if (r->cb) r->cb(r->user, &ev);

    uint8_t lc = r->lsf_known ? d.rcnt : d.lich_cnt;
    if (lc <= 5) {
        if (r->lsf_known && lc == 0) r->lich_have = 0;
        memcpy(&r->lich_buf[lc * 5], r->lsf_known ? d.rlich : d.lich, 5);
        r->lich_have |= (uint8_t)(1u << lc);
    }
    if (r->lich_have == 0x3F) {
        lsf_t l;
        memcpy(l.dst, &r->lich_buf[0], 6); memcpy(l.src, &r->lich_buf[6], 6);
        memcpy(l.type, &r->lich_buf[12], 2); memcpy(l.meta, &r->lich_buf[14], 14);
        memcpy(l.crc, &r->lich_buf[28], 2);
        if (LSF_CRC(&l) == (uint16_t)((l.crc[0] << 8) | l.crc[1]) && (!r->lsf_known || memcmp(r->lsfb, l.dst, 30))) {
            r->lsf_known = 1; r->st.lich_lsf++; lsf_store(r, &l);
            emit_lsf(r, M17RX_EV_LSF_LICH, &l, 1);
        }
        r->lich_have = 0;
    }
    return 1;
}

/* --- szukanie slowa synchronizacji na wyjsciu czesci liniowej korektora ------------------ */

static float preamble_score(const m17rx_t *r, uint32_t c)
{
    float corr = 0.0f, e = 0.0f;
    for (int m = 1; m <= 64; m++) {                 /* symbole -1..-64 przed slowem synchr. */
        float v = r->y[(c - 14 - 2 * m) & MASK];
        float s = (m & 1) ? -3.0f : 3.0f;
        corr += s * v; e += v * v;
    }
    return corr / m_sqrtf(e * 9.0f * 64.0f + 1e-20f);
}

static void queue_frame(m17rx_t *r, uint32_t c, int type)
{
    for (int i = 0; i < r->nq; i++)
        if ((r->qpos[i] > c ? r->qpos[i] - c : c - r->qpos[i]) < 8) return;   /* juz jest */
    if (r->nq < 4) { r->qpos[r->nq] = c; r->qtype[r->nq] = type; r->nq++; }
}

static void sync_logic(m17rx_t *r)
{
    uint32_t n = r->nx - 1;
    if (n < (uint32_t)(4 * D + 2 * 80)) return;
    uint32_t c = n - (uint32_t)(D + r->dly);      /* srodek symbolu, ktorego okno konczy sie na n */
    float y = 0.0f;
    for (int j = 0; j < M17RX_NFF; j++) y += r->wsync[j] * r->x[(n - (uint32_t)j) & MASK];
    r->y[c & MASK] = y;
    float corr = 0.0f, e = 0.0f;
    for (int s = 0; s < 8; s++) {
        float v = r->y[(c - 2 * (7 - s)) & MASK];
        corr += SYNC_LSF_SYM[s] * v; e += v * v;
    }
    float nc = corr / m_sqrtf(e * 72.0f + 1e-20f), anc = fabsf(nc);

    /* wykrywanie preambuly: ton 2400 Hz = 1/4 czestotliwosci probkowania, wiec mieszanie
       z e^{-j pi n/2} to tylko zamiana znakow; srednie wykladnicze ~64 probki */
    {
        float v = r->x[n & MASK];
        float re = 0.0f, im = 0.0f;
        switch (n & 3) { case 0: re = v; break; case 1: im = -v; break; case 2: re = -v; break; default: im = v; }
        const float a = 1.0f / 64.0f;
        r->tI += a * (re - r->tI); r->tQ += a * (im - r->tQ); r->tP += a * (v * v - r->tP);
        float ratio = (r->tI * r->tI + r->tQ * r->tQ) / (r->tP + 1e-20f);   /* czysty ton: 0,5 */
        if (ratio > 0.4f && r->pre_run > 64) { r->pI = r->tI; r->pQ = r->tQ; r->p_have = 1; }
        if (ratio > 0.3f) { r->pre_run++; if (r->pre_run > 96) r->pre_last = n; }
        else {
#ifdef M17RX_DEBUG
            if (r->pre_run > 96) { extern int printf(const char *, ...); printf("PRE koniec n=%u run=%d locked=%d cold_at=%u\n", (unsigned)n, r->pre_run, r->locked, (unsigned)r->cold_at); }
#endif
            if (r->pre_run > 96 && !r->locked && !r->cold_at) {
                /* takze z kalibracja: LSF szukany w calym oknie wlasnym modelem (pewniejsze niz
                   korelacja slowa synchr. przy dlugim "dzwonieniu" toru prawdziwego radia) */

#ifndef COLD_W
#define COLD_W 30        /* 8 za waskie dla toru plaskiego bez kalibracji (test_m17_link: LSF 0) */
#endif
                r->cold_lo = r->pre_last + 25 - COLD_W; r->cold_hi = r->pre_last + 26 + COLD_W;
                r->cold_at = r->cold_hi + 2 * 184 + 2 * D + 4;
            }
            r->pre_run = 0;
        }
        if (r->cold_at && c >= r->cold_at) {
            uint32_t lo = r->cold_lo, hi = r->cold_hi;
            r->cold_at = 0;
            if (!r->locked) cold_search(r, lo, hi);
        }
    }

    /* ramki z kolejki, ktore maja juz komplet probek */
    for (int i = 0; i < r->nq; i++) {
        if (c >= r->qpos[i] + 2 * 184 + 2 + 2 * D) {   /* okno ostatniego symbolu w pelni (+-dly) */
            uint32_t c0 = r->qpos[i]; int t = r->qtype[i];
            for (int j = i; j < r->nq - 1; j++) { r->qpos[j] = r->qpos[j + 1]; r->qtype[j] = r->qtype[j + 1]; }
            r->nq--; i--;
            int was = r->locked;
            r->st.syncs++;
#ifdef M17RX_DEBUG
            { extern int printf(const char *, ...); printf("SYNC %u %d locked=%d\n", (unsigned)c0, t, r->locked); }
#endif
            process_frame(r, c0, t);
            if (!was && r->locked) { r->nq = 0; break; }
        }
    }

    if (r->locked) {
        uint32_t exp = r->last_sync + FRAME_SPAN;
        if (c > exp + 3) {

            r->last_sync = exp;
            queue_frame(r, exp, 1);
            return;
        }
        if (c + 3 == exp) r->pend_corr = -1.0f;
        if (c + 3 >= exp && c <= exp + 3) {

            if (anc > r->pend_corr) { r->pend_corr = anc; r->pend_type = 1; r->best_c = c; }
            if (c == exp + 3) {
                uint32_t best = r->best_c;
                if (r->pend_corr < 0.35f) best = exp;
                r->last_sync = best;                /* tymczasowo; process_frame ustawi ostatecznie */
                queue_frame(r, best, r->pend_type);
            }
        }
        return;
    }
#ifndef M17RX_NO_FOLD

    {
        uint32_t fi = c % FRAME_SPAN;
        r->fold[fi] += FOLD_W * (-nc - r->fold[fi]);

        uint32_t cj = c - 4u, fj = cj % FRAME_SPAN;
        if (r->fold[fj] >= FOLD_THR && cj - r->fold_last >= FRAME_SPAN) {
            int mx = 1;
            for (uint32_t d = 1; d <= 3 && mx; d++)
                if (r->fold[(fj + d) % FRAME_SPAN] > r->fold[fj] || r->fold[(fj + FRAME_SPAN - d) % FRAME_SPAN] > r->fold[fj]) mx = 0;
            if (mx) {
                r->fold_last = cj; r->st.fold++; queue_frame(r, cj, 1);
#ifdef M17RX_DEBUG
                { extern int printf(const char *, ...); printf("FOLD c=%u f=%.2f\n", (unsigned)cj, r->fold[fj]); }
#endif
            }
        }
    }
#endif
    /* szukanie: lokalne maksimum powyzej progu */
    if (anc >= r->sync_thr && (!r->cand || anc > r->cand_corr)) {
        r->cand = c; r->cand_corr = anc; r->cand_type = (nc > 0) ? 0 : 1;
    }
    if (r->cand && c >= r->cand + 3) {
        uint32_t cc = r->cand; int ty = r->cand_type;
        r->cand = 0;
        if (ty == 0) {
#ifdef M17RX_DEBUG
            { extern int printf(const char *, ...); printf("CAND LSF c=%u corr=%.2f pre=%.2f\n", (unsigned)cc, r->cand_corr, preamble_score(r, cc)); }
#endif
            if (preamble_score(r, cc) > 0.5f) queue_frame(r, cc, 0);
        } else {
            for (int i = 0; i < 8; i++) {
                uint32_t p = r->strc[i];
                if (p && cc > p) {
                    uint32_t dd = cc - p;
                    if (dd + 2 >= FRAME_SPAN && dd <= FRAME_SPAN + 2) { queue_frame(r, p, 1); queue_frame(r, cc, 1); break; }
                }
            }
            r->strc[r->strc_i] = cc; r->strc_i = (r->strc_i + 1) & 7;
        }
    }
}

void m17rx_push(m17rx_t *r, const int16_t *s, int n)
{
    g_cur = r;
    for (int i = 0; i < n; i++) {
        memmove(r->rs_hist + 1, r->rs_hist, 15 * sizeof(float));
        r->rs_hist[0] = (float)s[i] * (1.0f / 32768.0f);
        while (r->rs_ph < M17RX_RS_L) {
            float v = 0.0f;
            for (int j = 0; j < M17RX_RS_T; j++) v += m17rx_rs[r->rs_ph][j] * r->rs_hist[j];
            r->x[r->nx & MASK] = v;
            r->nx++;
            sync_logic(r);
            r->rs_ph += M17RX_RS_M;
        }
        r->rs_ph -= M17RX_RS_L;
    }
}
