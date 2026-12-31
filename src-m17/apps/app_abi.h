/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */

#ifndef APP_ABI_H
#define APP_ABI_H
#include <stdint.h>

/* BETA 2: ABI 22 tylko w gospodarzu z DV_ROW (wiersz rozmowcy / pas TO/FROM); obrazy watku CW i moduly -- ABI 18 jak dotad
 * (M17/DMR maja w naglowku 6 i sprawdzaja host.abi w czasie pracy). */
#if !defined(DV_ROW)
#define APP_ABI        18u
#elif defined(FS_SZ)
#define APP_ABI        23u
#else
#define APP_ABI        22u
#endif
#define APP_ABI_MIN    6u
#define APP_MAGIC      "IC705APP"
#define APP_LOAD       0x20830E40u           /* arena, wykonywalna (verify_e140_mmu_xn.py) */
#define APP_ARENA_END  0x20849FC0u           /* 102 784 B (verify_e140_module_heap_region.py) */
#define APP_STACK      8192u                 /* stos funkcji: na koncu areny */
#define APP_MAX        (APP_ARENA_END - APP_LOAD - APP_STACK)
#define APP_LINES      7
#define APP_LINE_LEN   34
#define APP_EV_PICK    20                    /* touch(): kafelek funkcji w MODE -> MORE */

typedef struct app_host app_host_t;
struct app_rect;

typedef struct {
    uint32_t abi;
    /* wolane z zegara okna (zadanie ekranu), na wlasnym stosie funkcji */
    int  (*init)(const app_host_t *h);     /* 0 = OK */
    void (*tick)(void);                    /* ~1 400 razy/s; krotko (najwyzej kilka ms) */
    int  (*line)(int k, char *out);        /* wiersz okna 0..6 (<= 34 znaki): dlugosc (bity 0..7)
                                              | APP_COL(kolor) -- indeks palety radia, 0 = bialy */
    uint32_t (*sig)(void);                 /* zmiana = przerysuj okno */
    void (*touch)(int zone);               /* 0..2 strefy wierszy, 10 = UP, 11 = DN,
                                              APP_EV_PICK = wybrana w MODE -> MORE */
    void (*stop)(void);                    /* przed wylaczeniem: oddaj pamiec */
    char tile1[4], tile2[4];               /* napis kafelka */
    /* ABI 4: prostokaty (flagi, paski) rysowane po napisach; *out = tablica w pamieci funkcji,
     * zwraca liczbe (najwyzej APP_GFX_MAX).  Wspolrzedne wzgledem tresci okna; wiersz k: y = 27 + 21k. */
    int  (*gfx)(const struct app_rect **out);

    const struct app_fs *(*screen)(void);
} app_ops_t;
#define APP_FS_W       480
#define APP_FS_H       188
#define APP_FS_Y0      84

typedef struct app_fs {
    uint32_t frame;
    uint32_t depth;                        /* bity 0..7: ile razy BACK cofa; ABI 23: bity 8..15 rozmiar czcionki wierszy (0 = domyslny 19) */
} app_fs_t;

typedef struct app_rect { int16_t x, y, w, h; uint8_t col, pad[3]; } app_rect_t;   /* 12 B */
#define APP_COL(c)     ((int)((uint32_t)(c) << 18))

#define APP_TAB        '\t'
#define APP_LINE_MAX   63
#define APP_GFX_MAX    96

enum { C_WHITE = 15, C_BLACK = 13, C_LGREY = 57, C_GREY = 27, C_GREEN = 53, C_YELLOW = 39, C_ORANGE = 58,
       C_RED = 59, C_BLUE = 72, C_LBLUE = 78, C_DRED = 9, C_DGREY = 29 };

typedef struct {
    char     magic[8];      /* "IC705APP" */
    uint32_t abi;
    uint32_t load_addr;     /* = APP_LOAD */
    uint32_t file_size;     /* caly plik z naglowkiem */
    uint32_t bss_size;      /* do wyzerowania za plikiem */
    uint32_t crc32;         /* od +64 do konca pliku */
    uint32_t ops;           /* adres app_ops_t */
    char     name[8];
    uint32_t ro_size;
    uint32_t reserved[5];
} app_hdr_t;                /* 64 B */

/* Uslugi gospodarza (tablica w obrazie).  Wszystko wolane z zadania (zegar okna). */
struct app_host {
    uint32_t abi;
    void *(*alloc)(uint32_t n);
    void  (*release)(void *p);

    uint32_t (*audio_read)(uint32_t *pos, int16_t *out, uint32_t max);
    /* zegar RTC radia: sekunda doby + licznik probek dzwieku w chwili ostatniej zmiany
     * sekundy (do granic okienek 15 s) */
    void  (*clock)(uint32_t *sec_of_day, uint32_t *sample_at_sec);
    void *aux;  uint32_t aux_size;         /* szczyt RAM (bez pamieci podrecznej, XN) */

    int      (*tune)(uint32_t hz, int mode);
    uint32_t (*freq)(void);                /* biezaca czestotliwosc VFO, Hz */
    int       last_tune;                   /* wynik ostatniego strojenia: 0 OK, >0 NG radia */
    /* ABI 3 */
    uint32_t (*date)(void);                /* RRRRMMDD z zegara RTC radia */
    const char *(*mycall)(void);           /* MY Call radia: 8 znakow, dopelnione spacjami */
    /* Dziennik: dopisanie tekstu do C:\IC-705\Gps\FT8LOG.ADI (folder loggera GPS -- tam
     * zapis dziala, sprawdzone przez APRS v83+).  Bufor ma zostac nietkniety, dopoki
     * log_state() == 1.  Nowy plik dostaje naglowek ADIF.  0 = przyjete, -1 = zajete/za dlugie. */
    int  (*log_write)(const char *s, uint32_t n);
    int  (*log_state)(void);               /* 0 wolne (ostatni zapis OK), 1 trwa, < 0 kod bledu */
    /* ABI 6: odczyt FT8LOG.ADI po kawalku (<= 512 B) od poczatku; kolejne wywolania czytaja
     * dalej (plik otwarty do 5 s miedzy wywolaniami).  Gotowe, gdy log_state() != 1; ile
     * bajtow -- log_got (mniej niz n = koniec pliku; log_state() == -6 = brak pliku). */
    int  (*log_read)(char *buf, uint32_t n);
    uint32_t log_got;

    uint32_t radio_mode;

    uint32_t fs_cost;

    int (*position)(char *out, int max);

    int (*tx_start)(const uint8_t *d, uint32_t n, uint32_t lead, uint32_t f0_16);
    int (*tx_state)(void);                 /* 0 nic, 1 klucz/cisza, 2 ton, 3 odkluczanie */
    int (*tx_result)(void);                /* ostatni wynik: 1 wyslane, <0 powod (-41 limit, -31 brak toru WLAN, ...) */
    void (*tx_stop)(void);                 /* natychmiastowe odkluczenie */
    int (*tx_gate)(void);                  /* 0 = DATA MOD = WLAN (wolno), <0 = bramka zamknieta */

    uint32_t clock_src;

    void (*mem_diag)(uint32_t *o);
    volatile uint32_t *fault_rec;

    int32_t utc_off_min;

    int16_t *play_buf;
    uint32_t play_mask;
    volatile uint32_t play_w;              /* funkcja: zapisane probki */
    volatile uint32_t play_r;              /* gospodarz: odtworzone (albo odrzucone w nadawaniu) probki */

    int (*sleep_ms)(uint32_t ms);

    volatile const uint32_t *clk8k;

    int16_t *tx_buf;
    uint32_t tx_mask;
    volatile uint32_t tx_w;                /* funkcja: zapisane probki */
    volatile uint32_t tx_r;                /* gospodarz: wyslane probki */
    volatile uint32_t tx_sess;             /* gospodarz: numer PTT (z dzwiekiem z sieci) */
    volatile uint32_t tx_live;

    volatile uint32_t rec_off;

    volatile uint32_t tx_tail;

    int (*edit_text)(const char *title, char *buf, uint32_t max);
    volatile int32_t ed_res;

    const void *aprs_view;
    void (*aprs_ui_set)(const void *ops);
#if !defined(APPHOST_IMAGE) || defined(CW_PICK)

    uint32_t ext_id;
    int (*file_read)(const char *path, char *buf, uint32_t n);
#endif
#if !defined(APPHOST_IMAGE) || defined(CW_WIN)

    volatile uint32_t win_req, win_st;
    const char *win_buf; uint32_t win_mask;
    volatile uint32_t win_w, win_r;
#endif
#if !defined(APPHOST_IMAGE) || defined(CW_PANE)

    const uint8_t *win_row; volatile uint32_t win_rows;
    volatile uint32_t win_pitch;
#endif
#if !defined(APPHOST_IMAGE) || defined(CW_CALL)

    volatile char win_call[12]; volatile uint32_t win_lock;
#endif
#if !defined(APPHOST_IMAGE) || defined(DV_ROW)
    /* BETA 2 (31.12): pola M17 (ABI 19/20) i ekranu glownego D-STAR (ABI 21/22) -- PO polach CW, zeby CW.BIN v6 dzialal bez
     * zmian.  W obrazie sa tylko z DV_ROW (wtedy host.abi = 22); ABI 19/20 w tym obrazie puste (0), moduly sprawdzaja wskaznik. */

    int (*voice_read)(char *buf, uint32_t n);
    int (*voice_state)(void);
    uint32_t voice_got;
    /* ABI 20: moduł woła voice_pump() często w trakcie kodowania ramki (gdy zadanie ekranu, ktore normalnie
     * napelnia pierscien, jest zaglodzone) -- gospodarz dopelnia pierscien z karty, wiec strumien M17 nie ma
     * przerw (bez przerw odbiornik nie gubi nazwy stacji).  Bezpieczne na re-wejscie (straznik).  abi >= 20. */
    void (*voice_pump)(void);

    void (*dv_row)(const char *t, uint32_t n);

    void (*dv_pan)(const char *to, const char *to2, const char *fr, const char *fr2);
#endif
};
#define APP_EXT_FILE 0x31465743u               /* "CWF1": file_read */
#define APP_EXT_WIN  0x32465743u               /* "CWF2": file_read + okno RTTY */
#define APP_EXT_PANE 0x33465743u               /* "CWF3": jak wyzej + podglad i CW PITCH */
#define APP_EXT_CALL 0x34465743u               /* "CWF4": jak wyzej + znak korespondenta i kolory */
#endif
