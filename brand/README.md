# Lumos brand

Lumos turns a small Wi-Fi cube into a status light for your PC. The idea: **one thin light in the dark**. A small cube's square
frame glows; everything around it stays quiet.

![Lumos banner](banner.jpg)

The full guide is in **[BRAND.md](BRAND.md)**: the light and its rules, colours, type, the cube's
screens, and the window.

## In this folder

| File | What |
| --- | --- |
| `BRAND.md` | The brand guide. |
| `tokens.css`, `tokens.json` | Colours, fonts and the frame's glow as CSS variables and JSON. |
| `wordmark.svg`, `wordmark-light.svg` | "Lumos" in Runiga as outlines (no font needed): ink for light backgrounds, paper for dark. |
| `wordmark.png`, `wordmark-light.png` | The same, as large pictures. |
| `mark.svg`, `mark-512.png` | The mark: the cube's frame, lit. |
| `apple-touch-icon.png`, `favicon-32.png` | Ready-made icons. |
| `banner.jpg`, `social.jpg` | README banner and GitHub social preview. |
| `boards/` | Brand boards: logo, light and colour, type, the cube. |
| `screens/` | Each of the cube's screens, from the app's own painter. |
| `outline.py` | Turns the Runiga lettering into outlines: the wordmark SVGs and the app's section names. Needs the font, which is not in this repository. |
| `make.py` | Makes all the pictures above (see its first lines). |

## In short

- Night and paper for everything; colour only where there is light.
- One light: the thin frame, red to pink. Never a glow on a control.
- Runiga for the name and section names, JetBrains Mono for everything else.
- Still, not moving. The cube changes when something happens, then rests.

![Logo](boards/1-logo.jpg)
![Light and colour](boards/2-colour.jpg)
![Type](boards/3-type.jpg)
![The cube](boards/4-cube.jpg)
