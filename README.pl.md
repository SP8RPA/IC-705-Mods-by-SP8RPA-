<p align="center"><img src="images/logo.svg" width="110" alt="Logo SP8RPA"></p>

# IC-705 Mods by SP8RPA

**APRS, FT8, M17, DMR i dekoder CW w samym Icomie IC-705.**

### [▶ Zrób swoją paczkę na stronie](https://sp8rpa.github.io/IC-705-Mods-by-SP8RPA-/?lang=pl)

[Instalacja](INSTALL.pl.md) · [🇬🇧 English](README.md) · [☕ Ko-fi](https://ko-fi.com/sp8rpa)

<p align="center">
<img src="images/lcd-ft8.webp" width="48%" alt="FT8 on the IC-705"> <img src="images/lcd-aprs.webp" width="48%" alt="APRS on the IC-705"><br>
<img src="images/lcd-dmr.webp" width="48%" alt="DMR on the IC-705"> <img src="images/lcd-cw.webp" width="48%" alt="CW decoder on the IC-705"><br>
<img src="images/lcd-dmr-scope.webp" width="70%" alt="DMR caller shown on the IC-705 main screen">
</p>
<p align="center"><sub>Ekrany narysowane na wzór radia autora. Część danych jest przykładowa.</sub></p>

> ## ⚠ UWAGA
> - Nieoficjalna **beta**, tylko do **europejskiego IC-705 z firmware 1.40 (E1.40)**. Sprawdzana na jednym radiu.
> - Zmienia oprogramowanie i **może uszkodzić radio**. Robisz to na własną odpowiedzialność; autor nie odpowiada za szkody.
> - Potrafi **nadawać**. Potrzebna jest licencja krótkofalarska. Pierwsze próby rób na sztucznym obciążeniu, z najmniejszą mocą.

## Co to jest

IC-705 to świetne radio w teren, ale emisje cyfrowe zwykle wymagają laptopa albo tabletu. Ten projekt dodaje je do samego
radia. Fabryczne oprogramowanie Icoma zostaje, razem ze zwykłymi trybami, menu i D-STAR. Niewielki dodatek dopisuje
stronę **MORE** w panelu **MODE**, a nowe tryby wczytują się z karty SD, gdy je wybierzesz.

## Tryby

| Tryb | Odbiór | Nadawanie | Co dostajesz |
|---|---|---|---|
| **APRS** | ✔ | ✔ | lista stacji, pozycje i pogoda, wiadomości jak na czacie, beacon GPS ręczny i okresowy |
| **FT8** | ✔ | ✔ | dekodowanie w radiu, odpowiedź dotknięciem stacji, CQ, wybór pasma, dziennik ADIF na karcie SD |
| **M17** | ✔ | ✔ | otwarty głos cyfrowy (Codec 2) z mikrofonem i głośnikiem radia, znaki i CAN na ekranie |
| **DMR** | ✔ | ✔ | głos przez hotspot MMDVM w duplexie, TS1/TS2, grupy, wywołania prywatne, lista ulubionych |
| **CW** | ✔ | pamięci radia | dekoder z siecią neuronową, tekst na ekranie radia, pamięci klucza M1–M8 pod ręką |

- **APRS:** beacon korzysta z GPS radia. Ustaw `GPS TX Mode` na APRS, a odstęp w GPS Auto TX.
- **FT8:** dotknij CQ na liście, a radio poprowadzi łączność i zapisze ją w `FT8LOG.ADI`. **Zegar radia musi być dokładny** (GPS albo czas z sieci).
- **M17:** ekran główny pokazuje, kto kogo woła, podobnie jak w D-STAR.
- **DMR:** **najpierw wpisz własny DMR ID**, bez niego moduł nie nadaje. Domyślna grupa to 91. Przed każdym nadaniem radio wywołuje hotspot jak zwykły radiotelefon DMR, a bez odpowiedzi pokazuje `NO HOTSPOT`. Najlepiej działa, gdy D-STAR i M17 są w hotspocie wyłączone. Tylko użytek niekomercyjny, patrz [NOTICE.md](NOTICE.md).
- **CW:** wybierz CW-D, a tekst pojawi się w oknie dekodera radia. Znak `@` w pamięci klucza jest zastępowany ostatnio odebranym znakiem korespondenta. Wysyłane są tylko pamięci, które dotkniesz.

## Czego potrzebujesz

- **europejskiego IC-705 z firmware 1.40 (E1.40)**; inne wersje nie zadziałają,
- oryginalnego pliku Icoma **705E140** ze strony Icoma,
- karty microSD, naładowanej baterii i zasilacza.

## Instalacja w skrócie

1. Otwórz [stronę](https://sp8rpa.github.io/IC-705-Mods-by-SP8RPA-/?lang=pl) i wskaż swój plik 705E140. Paczkę robi Twoja przeglądarka, nic nie jest wysyłane.
2. Skopiuj folder `IC-705` z paczki na kartę SD.
3. Zaktualizuj radio plikiem **STEP1.dat**. Pokaże błąd DSP i nie będzie dźwięku. **Tak ma być.**
4. Zaktualizuj je plikiem **STEP2.dat**. Błąd zniknie.

**Zanim zaczniesz, przeczytaj [INSTALL.pl.md](INSTALL.pl.md).** Jest tam też droga powrotu do fabrycznego.

## Pytania

**Czy zadziała na wersji z USA, Japonii albo innej?** Nie. Strona przyjmuje tylko europejski plik E1.40.

**Czy fabryczne funkcje działają?** Mają działać jak dotąd. Jeśli coś nie działa, zgłoś to.

**Czy dwa nowe tryby mogą działać naraz?** Nie, wczytany jest zawsze jeden.

**Dlaczego nie ma tu gotowych plików aktualizacji?** Jest w nich oprogramowanie Icoma, którego nie wolno nam rozdawać. Strona dokłada nasze zmiany do Twojego własnego pliku.

Coś nie działa? [Zgłoś problem](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/issues): podaj tryb, co zostało zrobione, i dołącz zdjęcie ekranu.

## Licencja

Bezpłatne do prywatnego, niekomercyjnego użytku; moduł M17 na licencji GPL-3.0 lub nowszej, moduł DMR na własnych, niekomercyjnych warunkach. Zobacz [LICENSE.md](LICENSE.md) i [NOTICE.md](NOTICE.md).

Projekt nie jest związany z firmą Icom.
