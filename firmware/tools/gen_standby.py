# Makes firmware/main/standby_font.c: the standby screen's lettering, from JetBrains Mono
# (the PC app's font), as 16 see-through levels a pixel; and the glow of its frame as a table.
#   python tools/gen_standby.py
import math, os
from PIL import Image, ImageDraw, ImageFont

# JetBrains Mono from the app's own packages (bun install at the repo root)
FONT = os.path.join(os.path.dirname(__file__), "..", "..", "node_modules", "@fontsource", "jetbrains-mono", "files", "jetbrains-mono-latin-%d-normal.woff")
OUT = os.path.join(os.path.dirname(__file__), "..", "main", "standby_font.c")
FACES = [  # name, size in pixels, weight, characters
    ("big", 64, 600, "0123456789:"),
    ("small", 19, 500, "0123456789 ADFJMNOSTWabcdeghilnoprstuvy"),
]

def glyphs(size, weight, chars):
    f = ImageFont.truetype(FONT % weight, size)
    asc = f.getmetrics()[0]
    out = []
    for c in chars:
        adv = round(f.getlength(c))
        im = Image.new("L", (adv + size, size * 2), 0)
        ImageDraw.Draw(im).text((size // 2, 0), c, font=f, fill=255)
        box = im.getbbox()
        if not box: out.append((c, 0, 0, 0, 0, adv, b"")); continue
        g = im.crop(box); w, h = g.size; px = g.load()
        data = bytearray()
        for y in range(h):
            for x in range(0, w, 2):
                hi = (px[x, y] + 8) // 17; lo = (px[x + 1, y] + 8) // 17 if x + 1 < w else 0
                data.append((min(hi, 15) << 4) | min(lo, 15))
        # x: from the pen to the ink's left; y: from the baseline up to the ink's top
        out.append((c, w, h, box[0] - size // 2, asc - box[1], adv, bytes(data)))
    return out

def glow():
    """the frame's light at a distance from its line, in half pixels: 0..255, and its white core.
    Matches the PC app's painting: the line in full colour, three halos (the brightest wins, they
    don't add up to white), a little white in the line, and the faint tail cut to true black."""
    def line(d): return max(0.0, min(1.0, 1.6 + 0.5 - d))           # a 3.2 px line, half a pixel of edge
    # a 3.2 px line blurred by a gaussian of radius r: much fainter than the line, the wider r is
    def halo(d, r): return 0.5 * (math.erf((d + 1.6) / (r * math.sqrt(2))) - math.erf((d - 1.6) / (r * math.sqrt(2))))
    col, core = [], []
    for k in range(96):
        d = k / 2
        v = max(line(d), min(1.0, 0.55 * 1.6 * halo(d, 2)), min(1.0, 0.4 * 1.6 * halo(d, 6)), min(1.0, 0.25 * 1.6 * halo(d, 12)))
        col.append(v); core.append(0.18 * line(d))
    crush = lambda v: max(0, round((v * 255 - 26) * 255 / 229))
    return [crush(v) for v in col], [round(v * 255) for v in core]

src = ["// Made by tools/gen_standby.py from JetBrains Mono (SIL Open Font License 1.1). Don't edit.",
       '#include "standby_font.h"', ""]
for name, size, weight, chars in FACES:
    gl = glyphs(size, weight, chars)
    for c, w, h, x, y, adv, data in gl:
        if data: src.append(f"static const uint8_t {name}_{ord(c)}[] = {{{','.join(str(b) for b in data)}}};")
    src.append(f"const sb_glyph_t sb_{name}[] = {{")
    for c, w, h, x, y, adv, data in gl:
        src.append(f"  {{{ord(c)}, {w}, {h}, {x}, {y}, {adv}, {f'{name}_{ord(c)}' if data else 'NULL'}}},  // {c!r}")
    src.append("  {0}};")
    src.append("")
col, core = glow()
src.append(f"const uint8_t sb_glow[96] = {{{','.join(map(str, col))}}};")
src.append(f"const uint8_t sb_core[96] = {{{','.join(map(str, core))}}};")
open(OUT, "w", newline="\n").write("\n".join(src) + "\n")
print("wrote", OUT, os.path.getsize(OUT), "bytes")
