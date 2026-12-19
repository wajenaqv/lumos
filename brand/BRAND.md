# Lumos brand guide

Lumos turns a small Wi-Fi cube into a status light for your PC. The idea: **one thin light in the dark.** A small cube's square frame glows softly; it tells you you're on air, how long you've been at the PC, what the sky is doing. Everything around the light stays quiet: no glow on controls, no motion for its own sake, nothing cute, nothing that looks like a terminal.

![Lumos banner](banner.jpg)

This guide is for anyone building Lumos' screens: the cube's, the app's window, the README. The assets and tokens in this folder are the source of truth.

## Logo

![Logo board](boards/1-logo.jpg)

| File | Use |
| --- | --- |
| `wordmark-light.svg` | "Lumos", paper on night, as outlines. The default: Lumos lives on dark. |
| `wordmark.svg` | "Lumos", ink on paper, as outlines. |
| `wordmark-light.png`, `wordmark.png` | The same, as large pictures. |
| `mark.svg`, `mark-512.png` | The mark: the cube's square frame, lit red to pink. App icon, tray, favicon. |
| `apple-touch-icon.png`, `favicon-32.png` | Ready-made icons. |

- The wordmark is set in **Runiga** (by BrandSemut), a high-contrast display serif, with its "um" swash ligature, and is one colour: paper or ink. Never in the light's colours, never with a glow or an outline: the light belongs to the frame.
- Leave the height of the "L" clear around the wordmark, and a quarter of the mark's width around the mark.
- The font itself is not in this repository. The wordmark and the app's section names are outlines of it (`outline.py`).

## The light

The frame is the brand. On the cube it is drawn the same way by the app and by the cube's own clock:

- a square line **3.2 px** wide, **7 px** in from the screen's edge, with square corners;
- its colour runs from one colour to the other round the screen and back (Neon: `#FF1428` to `#FF3CA0`), a little turned;
- three soft halos (2, 6 and 12 px), where **the brightest wins** (summed, they go white on the cube's screen), and a touch of white in the line itself;
- the faint tail of the glow cut to true black, because the cube's screen shows its darkest shades as visible bands.

The values are in `tokens.json` under `frame`. The frame's colours are the owner's choice in the app (Neon, Ember, Dusk, Rose, Red, Red and white, White, Blue and orange, or two of their own); Neon is the brand's.

## Colours

![Light and colour board](boards/2-colour.jpg)

| Name | Hex | Role |
| --- | --- | --- |
| Night | `#0A0A0D` | The page. |
| Surface | `#121217` | Fields, anything raised. |
| Hairline | `#22232C` | Dividers and edges. |
| Paper | `#ECEDF2` | Text, and chosen controls (a chosen toggle, chip or segment is paper on night). |
| Grey | `#A3A8B5` | Labels. |
| Dim | `#8A8F9C` | Hints and captions. 4.5:1 on Night: don't go darker. |
| Neon red | `#FF1428` | The light, from. |
| Neon pink | `#FF3CA0` | The light, to. |
| On air | `#FF281E` to `#FF5F37` | The on air panel. |
| Ink | `#1E0404` | Letters on the on air panel. |
| Amber | `#FFB03C` | Muted. |
| Violet | `#9678FF` | Deafened. |
| Blurple | `#5865F2` | A Discord message. |

### Colour rules (firm)

1. **One light.** Colour appears only in the cube's frame, its preview and the colour swatches. Switches, sliders, buttons and chips are paper on night. Coloured glows on controls were tried and read as generic "cool dark UI".
2. **No glow on anything but the frame.** No coloured box-shadows, no text glow, no neon text.
3. **Readable greys.** Labels are Grey, hints are Dim; nothing smaller than 13 px goes darker than Dim.
4. **The states own their colour.** Red means on air, amber means muted, violet means deafened. Don't use them for anything else.

## Type

![Type board](boards/3-type.jpg)

- **Runiga** for the wordmark and section names only (in the app: Light, Weather, On air…), always as outlines: the app draws them from `src/headings.js`, so it needs no font. A new section name needs `outline.py` run again.
- **JetBrains Mono** for everything else: the cube's screens, labels, settings, numbers. Medium for text, SemiBold for figures (`6h 40m`), ExtraBold only for ON / AIR.
- Numbers are tabular (JetBrains Mono's are by nature), so times don't shift as they change.
- Centre figures by their ink, not their box: the temperature's degree sign hangs outside, and big numbers sit a pixel above true centre.

## The cube

![The cube board](boards/4-cube.jpg)

The cube's screen is 240×240. Its screens:

| Screen | When | Look |
| --- | --- | --- |
| At rest | always, otherwise | The frame; "AT PC / today"; the time at the PC, big digits with small grey units (`6h 40m`); a hairline; the temperature, the sky in a word, "feels". |
| On air | a program uses a microphone, or you're live in Discord voice | The whole screen lit red, ON and AIR stacked in Ink, what caused it below. Readable from the door. |
| Muted | in a Discord call, muted | An amber frame, MUTED, the channel, who's there and for how long. |
| Deafened | in a Discord call, deafened | A violet frame, DEAFENED, the same lines. |
| Message | someone wrote to you on Discord | A blurple frame, who wrote, where. For 7 seconds, then back. |
| PC off | the PC is off or Lumos isn't running | The cube draws its own clock: the frame in your colours, the time, the date. |

- **Still.** A screen changes when something happens and then rests. Animation was tried (fluted glass, a breathing music ring) and felt busy on a small screen.
- **The weather is a word** ("Clear", "Rain"), never an icon.
- **No names of places or people the owner didn't choose to show.**

## The window

The app's window is the calm version of the brand: lightless, so the cube's preview is the only light in it.

- The cube's live preview on the left, in a dark rounded bezel, with the screens to look at below it and a readout of what Lumos sees right now.
- Settings on the right as plain sections on hairlines, no cards. Section names in Runiga.
- Switches and chosen controls in paper; focus is a 2 px paper ring.
- Every change says what happened ("Saved · sent to the cube"), or what failed.

## GitHub social preview

Upload `social.jpg` in the repository's Settings, under Social preview.
