# Installation

[🇵🇱 Po polsku](INSTALL.pl.md)

**Two update files, always in this order: STEP1, then STEP2.**
After STEP1 alone the radio has no audio, so do both in one go.

## Before you start

- The radio must be a European IC-705. Use a charged battery **and** a power supply.
- Save your settings to the SD card.
- Put `STEP1.dat`, `STEP2.dat` **and the original `705E140.dat`** in the `IC-705` folder of the card.
- Put the files from `Apps` in `IC-705\Apps`.

## Steps

1. Install **STEP1.dat** with the radio's normal firmware update from the SD card.
2. The radio starts and shows **"DSP/FPGA firmware is wrong version"**; audio does not work.
   **This is expected. Go straight to the next step.**
3. Install **STEP2.dat** the same way. The screen must show that the **DSP is being updated**.
4. The error is gone and the new modes are in **MODE → MORE**.

If the error stays after step 3, repeat both updates.

## Back to stock

Install **STEP1.dat, then the original 705E140.dat**. The original file alone is not enough.
This has been confirmed on a real radio.
