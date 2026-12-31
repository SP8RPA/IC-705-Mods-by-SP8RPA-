# Installation / Instalacja

**Two update files, always in this order: STEP1, then STEP2.** / ***Dwa pliki, zawsze po kolei: STEP1, potem STEP2.***

Why two: the radio rewrites its audio-processor program only when the version number differs. Step 1 sets
a temporary number, step 2 installs the right program.
*Dlaczego dwa: radio zapisuje program procesora dźwięku tylko wtedy, gdy zmienia się numer wersji. Krok 1 wpisuje
numer tymczasowy, krok 2 wgrywa właściwy program.*

## Before you start / Zanim zaczniesz

- The radio must be a European IC-705. Charged battery **and** a power supply. / *Europejskie IC-705. Naładowana bateria **i** zasilacz.*
- Save your settings to the SD card. / *Zapisz ustawienia radia na karcie SD.*
- Put `STEP1.dat`, `STEP2.dat` **and the original `705E140.dat`** in the `IC-705` folder of the card. / *Wgraj na kartę, do folderu `IC-705`, oba pliki **i oryginalny `705E140.dat`**.*
- Put the files from `Apps` in `IC-705\Apps`. / *Pliki z `Apps` wgraj do `IC-705\Apps`.*

## Steps / Kroki

1. Install **STEP1.dat** with the radio's normal firmware update from the SD card. / *Wgraj **STEP1.dat** zwykłą aktualizacją firmware z karty SD.*
2. The radio starts and shows **"DSP/FPGA firmware is wrong version"**; audio does not work.
   **This is expected. Go straight to the next step.** / *Radio pokaże ten błąd i nie będzie dźwięku.
   **Tak ma być. Od razu przejdź dalej.***
3. Install **STEP2.dat** the same way. The screen must show that the **DSP is being updated**. / *Wgraj tak samo
   **STEP2.dat**. Na ekranie musi być widać **aktualizację DSP**.*
4. The error is gone and the new modes are in **MODE → MORE**. / *Błąd znika, a nowe tryby są w **MODE → MORE**.*

If the error stays after step 2, repeat both steps. / *Jeśli błąd zostaje po kroku 2, powtórz oba kroki.*

## Back to stock / Powrót do fabrycznego

Install **STEP1.dat, then the original 705E140.dat**. The original file alone would leave the changed
audio-processor program in the radio, because its version number is the same.
*Wgraj **STEP1.dat, a potem oryginalny 705E140.dat**. Sam oryginalny plik zostawiłby w radiu zmieniony program
procesora dźwięku, bo ma ten sam numer wersji.*

This way back follows from the version rule; it has not been separately confirmed on a radio yet.
*Ta droga powrotu wynika z zasady numeru wersji; nie była jeszcze osobno potwierdzona na radiu.*
