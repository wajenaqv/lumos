<div align="center">

<img src="brand/banner.jpg" alt="Lumos: a small cube with a thin glowing frame, showing time at the PC and the weather" width="100%">

# Lumos

Lumos turns a small Wi-Fi weather cube into a quiet status light for your PC: a thin glowing
frame, your time at the PC today and the weather; the whole screen red when you're on air;
your Discord mute and voice state; and its own clock when the PC is off.

[What it does](#what-it-does) ·
[Install](#install) ·
[Discord](#discord) ·
[Privacy](#privacy) ·
[Brand](brand/README.md)

</div>

---

## What it does

| | |
| --- | --- |
| **At rest** | A thin frame of light, your time at the PC today, the temperature and the sky in a word |
| **On air** | The whole screen red while a program uses your microphone, or you're live in a Discord voice channel |
| **Muted, deafened** | A calmer panel while you're in a Discord call but not heard, with who's there and for how long |
| **Messages** | Who wrote to you on Discord, for a few seconds |
| **PC off** | The cube draws its own clock, in your colours |
| **Your light** | Eight frame colours or your own, and the brightness |

<p align="center">
<img src="brand/screens/rest.png" width="24%" alt="At rest">
<img src="brand/screens/air.png" width="24%" alt="On air">
<img src="brand/screens/muted.png" width="24%" alt="Muted">
<img src="brand/screens/standby.png" width="24%" alt="PC off">
</p>

Lumos is two parts: a Windows tray app (this repo's root, Tauri) that paints the screens and sends them over Wi-Fi, and replacement firmware for the cube ([`firmware/`](firmware/README.md)).

<p align="center"><img src="docs/images/window.png" width="80%" alt="The Lumos window: the cube's live preview, and the settings"></p>

## The cube

The JUZIPi "SD PRO" smart weather clock, hardware revision **SDC2** (ESP8684 / ESP32-C2, 240×240 ST7789 screen). Its stock firmware stays on the clock as a way back.

The firmware is installed over Wi-Fi through the clock's own update page: no cables, no soldering.

## Install

### 1. The firmware

1. Take `SDC2_lumos-<version>.bin` from the [latest release](https://github.com/wajenaqv/lumos/releases/latest), or build it (see `firmware/`). The file name must start with `SDC2`.
2. Open the clock's address in a browser on the same Wi-Fi, choose the firmware update, and upload the file. If it says *Not enough OTA partition space*, unplug the clock, plug it back in, wait for the weather to show, and try again.
3. The clock restarts into Lumos. Its status screen shows its address.
4. On that address's page, set the **PC address** to your PC's local address (the Lumos app shows it under *Cube*).

**The way back:** the Lumos firmware's page has *Back to the original firmware*. The firmware also returns to the stock one by itself after 3 failed starts in a row, or if it is unplugged 3 times within 10 seconds of powering up.

### 2. The app

Paste this into PowerShell:

```powershell
irm https://raw.githubusercontent.com/wajenaqv/lumos/main/install.ps1 | iex
```

It installs the latest release for your user only (no admin) and starts it. Or download `Lumos_<version>_x64-setup.exe` from the [latest release](https://github.com/wajenaqv/lumos/releases/latest) and run it: it isn't code-signed, so Windows shows **"Windows protected your PC"**; choose **More info**, then **Run anyway**.

Lumos starts with Windows and lives in the tray. The cube connects to it by itself.

In the window, pick:
- **Light:** the frame's colours and the brightness
- **Weather:** a place to show the weather for
- **On air:** the programs that never count
- **Discord:** your mute and voice state, if you link it

## Discord

Lumos reads your voice state from the Discord app on your PC through Discord's local RPC. This needs a Discord application of your own:

1. Open discord.com/developers/applications and click **New Application**.
2. Under **OAuth2**, add the redirect `http://127.0.0.1`.
3. Paste its client ID and a new client secret into Lumos, then click **Authorize** in Discord.

The keys and the token stay on your PC, in Lumos' settings folder.

## Privacy

Nothing about you leaves your PC except:
- the place you chose, sent to [Open-Meteo](https://open-meteo.com) for the weather every 10 minutes;
- Discord's one-time "yes", exchanged with Discord for a token.

Time at the PC is kept as one number a day, on your PC. The screen's pictures go only to the cube on your network.

## Build

App: [Bun](https://bun.sh), Rust, then `bun install` and `bun run tauri build` (or `bun run tauri dev`).

Firmware: ESP-IDF 5.5.1, then `firmware/build.cmd`. See `firmware/README.md`.

## Credits

- Brand: [`brand/`](brand/README.md), with the guide in [BRAND.md](brand/BRAND.md).
- Fonts: [JetBrains Mono](https://www.jetbrains.com/lp/mono/) (SIL Open Font License, `src-tauri/fonts/OFL.txt`). The Lumos wordmark is set in Runiga; the font itself is not included.
- Weather: [Open-Meteo](https://open-meteo.com).

MIT License.
