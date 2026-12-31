<p align="center"><img src="images/logo.svg" width="110" alt="SP8RPA logo"></p>

# IC-705 Mods by SP8RPA

[![Downloads](https://img.shields.io/github/downloads/SP8RPA/IC-705-Mods-by-SP8RPA-/total?label=downloads)](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/releases)
[![Version](https://img.shields.io/github/v/release/SP8RPA/IC-705-Mods-by-SP8RPA-?include_prereleases&label=version)](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/releases)
[![Stars](https://img.shields.io/github/stars/SP8RPA/IC-705-Mods-by-SP8RPA-?style=flat)](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/stargazers)
[![Issues](https://img.shields.io/github/issues/SP8RPA/IC-705-Mods-by-SP8RPA-)](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/issues)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-support-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/sp8rpa)

**APRS, FT8, M17, DMR and a CW decoder built into your Icom IC-705.**
You choose them on the radio, next to the stock modes. No computer, no phone and no extra box while operating.

### [▶ Make your package on the web page](https://sp8rpa.github.io/IC-705-Mods-by-SP8RPA-/)

[🇬🇧 English](#english) · [🇵🇱 Po polsku](#po-polsku) · [Installation / Instalacja](INSTALL.md) · [☕ Ko-fi](https://ko-fi.com/sp8rpa)

<p align="center">
<img src="images/screen-ft8.webp" width="48%" alt="FT8 on the IC-705"> <img src="images/screen-aprs.webp" width="48%" alt="APRS on the IC-705"><br>
<img src="images/screen-dmr.webp" width="48%" alt="DMR on the IC-705"> <img src="images/screen-cw.webp" width="48%" alt="CW decoder on the IC-705"><br>
<img src="images/screen-dmr-scope.webp" width="70%" alt="DMR caller shown on the IC-705 main screen">
</p>
<p align="center"><sub>Screens redrawn from the author’s radio. Some data are examples. / Ekrany narysowane na wzór radia autora. Część danych jest przykładowa.</sub></p>

> ## ⚠ WARNING / UWAGA
> - Unofficial **beta**, only for the **European IC-705 with firmware 1.40 (E1.40)**. Tested on one radio.
> - It changes the firmware and **may damage your radio**. You do it at your own risk; the author accepts no responsibility.
> - It can **transmit**. You need an amateur licence. Make the first tests into a dummy load, at the lowest power.
>
> - *Nieoficjalna **beta**, tylko do **europejskiego IC-705 z firmware 1.40 (E1.40)**. Sprawdzana na jednym radiu.*
> - *Zmienia oprogramowanie i **może uszkodzić radio**. Robisz to na własną odpowiedzialność; autor nie odpowiada za szkody.*
> - *Potrafi **nadawać**. Potrzebna jest licencja krótkofalarska. Pierwsze próby rób na sztucznym obciążeniu, z najmniejszą mocą.*

# English

## What it is

The IC-705 is a fine portable radio, but digital modes usually mean carrying a laptop or a tablet. This project adds
them to the radio itself. The stock Icom firmware stays, with its normal modes, menus and D-STAR. A small addition
puts a **MORE** page in the **MODE** panel, and the new modes are loaded from the SD card when you pick them.

## Modes

| Mode | Receive | Transmit | What you get |
|---|---|---|---|
| **APRS** | ✔ | ✔ | station list, positions and weather, chat-style messages, manual and periodic GPS beacon |
| **FT8** | ✔ | ✔ | decoding on the radio, tap a station to answer, CQ, band selection, ADIF log on the SD card |
| **M17** | ✔ | ✔ | open digital voice (Codec 2) with the radio's own microphone and speaker, calls and CAN on screen |
| **DMR** | ✔ | ✔ | voice through an MMDVM duplex hotspot, TS1/TS2, talkgroups, private calls, favourites list |
| **CW** | ✔ | stock memories | neural-network decoder with text on the radio's screen, keyer memories M1–M8 at hand |

### APRS
Received stations go to a list with position, distance and weather data. You can exchange messages in a chat view.
The beacon uses the radio's GPS: set `GPS TX Mode` to APRS, and choose the interval with GPS Auto TX.

### FT8
The radio decodes FT8 and shows the messages in a table with country flags and signal levels. Tap a CQ to answer it; the
radio leads the contact step by step and writes it to `FT8LOG.ADI`. **Set the radio's clock accurately** (GPS or network time).

### M17
Open digital voice with no patented codec. The main screen shows who is calling whom, as in D-STAR.

### DMR
**Enter your own DMR ID first**; without it the module does not transmit. The default talkgroup is 91. Before each transmission
the radio wakes the hotspot, as a normal DMR handheld does, and shows `NO HOTSPOT` when there is no answer. It works
best with D-STAR and M17 switched off in the hotspot. Non-commercial use only, see [NOTICE.md](NOTICE.md).

### CW
Pick CW-D and the decoder text appears in the radio's own decode window. Put `@` in a keyer memory and it is replaced
with the last call sign heard. Only the memories you tap are sent, by the radio's own keyer.

## What you need

- a **European IC-705 with firmware 1.40 (E1.40)**; other regional versions will not work,
- Icom's original **705E140** file, from Icom's website,
- a microSD card, a charged battery and a power supply.

## Installation in short

1. Open the [web page](https://sp8rpa.github.io/IC-705-Mods-by-SP8RPA-/) and choose your 705E140 file. Your browser makes the package; nothing is uploaded.
2. Copy the `IC-705` folder from the package to the SD card.
3. Update the radio with **STEP1.dat**. It then shows a DSP error and has no audio. **This is expected.**
4. Update it with **STEP2.dat**. The error disappears.

**Read [INSTALL.md](INSTALL.md) before you start.** It also describes the way back to stock.
Without the page: `python3 tools/make_firmware.py 705E140.dat`, then copy `Apps` to `IC-705\Apps`.

## Questions

**Will it work on my USA, Japanese or other IC-705?** No. The page accepts only the European E1.40 file.

**Do the stock functions still work?** They are meant to work as before. Please report anything that does not.

**Can two new modes run at once?** No, one module is loaded at a time.

**Why are there no ready update files here?** They contain Icom's firmware, which we may not share. The page adds our changes to your own copy.

Found a problem? [Open an issue](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/issues) with the mode, what you did and a photo of the screen.

---

# Po polsku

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

1. Otwórz [stronę](https://sp8rpa.github.io/IC-705-Mods-by-SP8RPA-/) i wskaż swój plik 705E140. Paczkę robi Twoja przeglądarka, nic nie jest wysyłane.
2. Skopiuj folder `IC-705` z paczki na kartę SD.
3. Zaktualizuj radio plikiem **STEP1.dat**. Pokaże błąd DSP i nie będzie dźwięku. **Tak ma być.**
4. Zaktualizuj je plikiem **STEP2.dat**. Błąd zniknie.

**Zanim zaczniesz, przeczytaj [INSTALL.md](INSTALL.md).** Jest tam też droga powrotu do fabrycznego.

## Pytania

**Czy zadziała na wersji z USA, Japonii albo innej?** Nie. Strona przyjmuje tylko europejski plik E1.40.

**Czy fabryczne funkcje działają?** Mają działać jak dotąd. Jeśli coś nie działa, zgłoś to.

**Czy dwa nowe tryby mogą działać naraz?** Nie, wczytany jest zawsze jeden.

**Dlaczego nie ma tu gotowych plików aktualizacji?** Jest w nich oprogramowanie Icoma, którego nie wolno nam rozdawać. Strona dokłada nasze zmiany do Twojego własnego pliku.

Coś nie działa? [Zgłoś problem](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/issues): podaj tryb, co zostało zrobione, i dołącz zdjęcie ekranu.

---

## Licence / Licencja

Free for private, non-commercial use; the M17 module is GPL-3.0-or-later, the DMR module has its own non-commercial terms. See [LICENSE.md](LICENSE.md) and [NOTICE.md](NOTICE.md).
*Bezpłatne do prywatnego, niekomercyjnego użytku; moduł M17 na licencji GPL-3.0 lub nowszej, moduł DMR na własnych, niekomercyjnych warunkach.*

Not affiliated with or endorsed by Icom Inc. / *Projekt nie jest związany z firmą Icom.*
