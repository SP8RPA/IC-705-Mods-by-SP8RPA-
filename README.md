# IC-705 Mods by SP8RPA

[![Downloads](https://img.shields.io/github/downloads/SP8RPA/IC-705-Mods-by-SP8RPA-/total?label=downloads)](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/releases)
[![Version](https://img.shields.io/github/v/release/SP8RPA/IC-705-Mods-by-SP8RPA-?include_prereleases&label=version)](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/releases)
[![Stars](https://img.shields.io/github/stars/SP8RPA/IC-705-Mods-by-SP8RPA-?style=flat)](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/stargazers)
[![Issues](https://img.shields.io/github/issues/SP8RPA/IC-705-Mods-by-SP8RPA-)](https://github.com/SP8RPA/IC-705-Mods-by-SP8RPA-/issues)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-support-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/sp8rpa)

**APRS, FT8, M17, DMR and CW decoding directly on the Icom IC-705. No computer needed on the air.**
*APRS, FT8, M17, DMR i dekoder CW bezpośrednio w radiu Icom IC-705. Bez komputera w czasie pracy.*

**[☕ Support my projects on Ko-fi · Wesprzyj moje projekty](https://ko-fi.com/sp8rpa)**

> ## ⚠ WARNING / UWAGA
> - Unofficial **beta**, only for the **European IC-705 with firmware 1.40 (E1.40)**. Tested on one radio.
> - It changes the firmware and **may damage your radio**. You do it at your own risk; the author accepts no responsibility.
> - It can **transmit**. You need an amateur licence. Make the first tests into a dummy load, at the lowest power.
>
> - *Nieoficjalna **beta**, tylko do **europejskiego IC-705 z firmware 1.40 (E1.40)**. Sprawdzana na jednym radiu.*
> - *Zmienia oprogramowanie i **może uszkodzić radio**. Robisz to na własną odpowiedzialność; autor nie odpowiada za szkody.*
> - *Potrafi **nadawać**. Potrzebna jest licencja krótkofalarska. Pierwsze próby rób na sztucznym obciążeniu, z najmniejszą mocą.*

## Modes / Tryby

| Mode | Receive / Odbiór | Transmit / Nadawanie |
|---|---|---|
| **APRS** | stations, messages / stacje, wiadomości | beacon, messages / beacon, wiadomości |
| **FT8** | ✔ | ✔ |
| **M17** | voice / głos | voice from the built-in microphone / głos z wbudowanego mikrofonu |
| **DMR** | voice / głos | voice, through an MMDVM duplex hotspot / głos, przez hotspot MMDVM w duplexie |
| **CW** | decoder / dekoder | the radio's own M1–M8 memories / pamięci M1–M8 radia |

The modes are under **MODE → MORE**. Stock functions stay in place. / *Tryby są w **MODE → MORE**. Funkcje fabryczne zostają.*

**DMR:** enter your own DMR ID in the radio first; without an ID the module does not transmit. The default talkgroup is 91.
It is for non-commercial use only and uses the patented AMBE+2 voice codec, see [NOTICE.md](NOTICE.md).
*DMR: najpierw wpisz w radiu własny DMR ID; bez ID moduł nie nadaje. Domyślna grupa to 91. Tylko do użytku niekomercyjnego;
używa opatentowanego kodeka głosu AMBE+2, patrz [NOTICE.md](NOTICE.md).*

## ▶ Get your package / Pobierz paczkę: **https://sp8rpa.github.io/IC-705-Mods-by-SP8RPA-/**

On the page you choose Icom's original **705E140** file. Your browser makes the package: two update files and the
SD card files. Nothing is uploaded. Then install **both** files in order.
*Na stronie wskazujesz oryginalny plik Icoma **705E140**. Przeglądarka robi paczkę: dwa pliki aktualizacji i pliki
na kartę SD. Nic nie jest wysyłane. Potem wgrywasz **oba** pliki po kolei.*

**First read [INSTALL.md](INSTALL.md)**: after step 1 the radio shows an error, and that is expected.
***Najpierw przeczytaj [INSTALL.md](INSTALL.md)**: po kroku 1 radio pokazuje błąd i tak ma być.*

Without the page / Bez strony: `python3 tools/make_firmware.py 705E140.dat`, and copy `Apps` to `IC-705\Apps` on the card.

## Licence / Licencja

Free for private, non-commercial use; the M17 module is GPL-3.0-or-later, the DMR module has its own non-commercial terms. See [LICENSE.md](LICENSE.md) and [NOTICE.md](NOTICE.md).
*Bezpłatne do prywatnego, niekomercyjnego użytku; moduł M17 na licencji GPL-3.0 lub nowszej.*
