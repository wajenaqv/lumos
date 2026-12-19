# Lumos firmware for the SDC2 clock

Replacement firmware for the JUZIPi "SD PRO" smart weather clock, revision SDC2 (ESP8684 / ESP32-C2,
4 MB flash, ST7789 240x240: SCLK 1, MOSI 2, DC 0, RST 3, CS tied low, backlight 5 active-low,
SPI mode 3). Its internal name is `clocktty` (that name marks it in the flash: keep it).

## What it does

- Joins the Wi-Fi the stock firmware saved (or opens a setup network, `clocktty-setup`).
- Connects out to the Lumos app on the PC (address and port set on its web page) and draws the
  pictures it sends. The wire format is at the top of `main/main.c`.
- When no PC is there, draws its own clock (internet time) in the app's frame colours.
- Serves a small settings page: PC address, Wi-Fi, screen, and **Back to the original firmware**.

## Safety net

The clock has no serial port, so the firmware guards its own way back to the stock firmware,
which stays in the other app slot:
- 3 starts in a row that don't last a minute: back to stock.
- First run: if nothing reaches it (page or PC) within 10 minutes: back to stock.
- Unplugged 3 times within 10 s of powering up: back to stock.

## Build

ESP-IDF 5.5.1 (`IDF_PATH`, or `%USERPROFILE%\esp\esp-idf-v5.5.1`), then `build.cmd`
(first time: `idf.py set-target esp32c2`). The output is `build\clocktty.bin`; copy it as
`SDC2_lumos-<version>.bin` to install it through the stock update page, which only takes names
starting with `SDC2` and files up to about 640 KB.

`tools/`:
- `gen_standby.py` makes `main/standby_font.c` (the clock's lettering) from JetBrains Mono
  (run `bun install` at the repo root first).
- `fxsim/` runs the screen code on a PC (MSVC) and writes frames to look at.
- `serve-firmware.js` serves a built file to a phone on the clock's Wi-Fi with a button that sends
  it to the clock's update page (for a PC that can't reach the clock's network itself).
- `gen_tables.py` makes `main/fx_tables.c` for the eclipse light (left out of the clock's build
  for room; the PC rig uses it).
