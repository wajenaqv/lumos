# Turns Lumos' Runiga lettering into outlines, so nothing needs the font itself (which is licensed to
# its owner and not in this repository):
#   python brand/outline.py      (needs assets/fonts/Runiga.otf)
# Writes brand/wordmark.svg (ink), brand/wordmark-light.svg (paper), and src/headings.js (the app's
# section names as SVG paths).
import json, os
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
FONT = os.path.join(ROOT, "assets", "fonts", "Runiga.otf")

font = TTFont(FONT)
glyphs = font.getGlyphSet()
cmap = font.getBestCmap()
upm = font["head"].unitsPerEm
hhea = font["hhea"]


def outline(names):
    """SVG path data for a row of glyphs, y down, the baseline at the font's ascender; and its width."""
    pen = SVGPathPen(glyphs, ntos=lambda v: ("%.1f" % v).rstrip("0").rstrip("."))
    x = 0
    for n in names:
        glyphs[n].draw(TransformPen(pen, (1, 0, 0, -1, x, hhea.ascent)))
        x += glyphs[n].width
    return pen.getCommands(), x


def names_for(text):
    return [cmap[ord(c)] for c in text]


def ink_box(names):
    """The ink's left, top, right and bottom in the outline's coordinates."""
    from fontTools.pens.boundsPen import BoundsPen
    b = BoundsPen(glyphs)
    x = 0
    for n in names:
        glyphs[n].draw(TransformPen(b, (1, 0, 0, -1, x, hhea.ascent)))
        x += glyphs[n].width
    return b.bounds


# the wordmark: L, the "um" swash ligature, o, s
WORD = ["L", "um.liga", "o", "s"]
d, _ = outline(WORD)
l, t, r, b = ink_box(WORD)
pad = round((b - t) * 0.04)
vb = f"{l - pad:.0f} {t - pad:.0f} {r - l + 2 * pad:.0f} {b - t + 2 * pad:.0f}"
h = 104
w = round(h * (r - l + 2 * pad) / (b - t + 2 * pad))
for name, colour in (("wordmark.svg", "#0E0E12"), ("wordmark-light.svg", "#ECEDF2")):
    open(os.path.join(HERE, name), "w", newline="\n").write(
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{vb}" width="{w}" height="{h}" role="img" aria-label="Lumos">\n'
        f"<title>Lumos</title>\n<path fill=\"{colour}\" d=\"{d}\"/>\n</svg>\n"
    )

# the app's section names: path data in font units, with the box from the ascender to the descender
HEADINGS = ["Lumos", "Light", "Weather", "On air", "Discord", "Time", "Time at the PC", "Cube", "App"]
out = {"unitsPerEm": upm, "ascent": hhea.ascent, "descent": hhea.descent, "words": {}}
for text in HEADINGS:
    names = WORD if text == "Lumos" else names_for(text)
    dd, width = outline(names)
    out["words"][text] = {"d": dd, "width": width}
open(os.path.join(ROOT, "src", "headings.js"), "w", newline="\n").write(
    "// Lumos' section names in Runiga, as outlines (made by brand/outline.py: the font itself is not\n"
    "// in this repository).\n"
    f"export default {json.dumps(out, separators=(',', ':'))};\n"
)
print("ok", vb, w, h)
