# Makes Lumos' brand pictures from the app's own screens (cargo run --example screens -- brand/.screens)
# and the wordmark:   python brand/make.py
# Writes: banner.jpg, social.jpg, mark.svg, mark-*.png, favicon-32.png, apple-touch-icon.png,
# wordmark.png, wordmark-light.png, boards/*.jpg, screens/*.png
import math, os
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SCREENS = os.path.join(HERE, ".screens")
FONTS = os.path.join(ROOT, "src-tauri", "fonts")
SOURCE_WORDMARK = os.path.join(HERE, "wordmark-light.png")  # without the font: a large picture of the wordmark
RUNIGA = os.path.join(ROOT, "assets", "fonts", "Runiga.otf")  # licensed to the owner, not in the repository
UM = "\uf03f"  # Runiga's "um" swash ligature

NIGHT, SURFACE, HAIRLINE = (10, 10, 13), (18, 18, 23), (34, 35, 44)
PAPER, GREY, DIM = (236, 237, 242), (163, 168, 181), (138, 143, 156)
NEON_A, NEON_B = (255, 20, 40), (255, 60, 160)


def mono(size, weight="Medium"):
    return ImageFont.truetype(os.path.join(FONTS, f"JetBrainsMono-{weight}.ttf"), size)


def screen(name):
    raw = open(os.path.join(SCREENS, name + ".rgba"), "rb").read()
    return Image.frombytes("RGBA", (240, 240), raw).convert("RGB")


def runiga_text(text, height, colour=PAPER):
    """Text in Runiga at a capital height of `height` pixels, cut to its ink (drawn 3x, then shrunk)."""
    probe = ImageFont.truetype(RUNIGA, 1000)
    l, t, r, bot = probe.getbbox("H")
    f = ImageFont.truetype(RUNIGA, round(height * 3 * 1000 / (bot - t)))
    im = Image.new("L", (int(f.getlength(text)) + height * 12, height * 12), 0)
    ImageDraw.Draw(im).text((height * 3, height * 3), text, font=f, fill=255)
    a = im.crop(im.getbbox())
    a = a.resize((round(a.width / 3), round(a.height / 3)), Image.LANCZOS)
    out = Image.new("RGBA", a.size, colour + (0,))
    out.putalpha(a)
    return out


def wordmark(height, colour=PAPER):
    """The wordmark (set in Runiga) at a height, in one colour, on transparent."""
    if os.path.exists(RUNIGA):
        return runiga_text("L" + UM + "os", height, colour)
    src = Image.open(SOURCE_WORDMARK).convert("RGBA")
    a = src.getchannel("A")
    w = round(src.width * height / src.height)
    a = a.resize((w, height), Image.LANCZOS)
    out = Image.new("RGBA", (w, height), colour + (0,))
    out.putalpha(a)
    return out


def cube(size, scr, tilt_light=True):
    """The cube seen from the front: a dark rounded body, the square screen set in a black bezel."""
    S = 4
    W = size * S
    body = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    d = ImageDraw.Draw(body)
    r = int(W * 0.12)
    d.rounded_rectangle((0, 0, W - 1, W - 1), radius=r, fill=(22, 22, 27, 255))
    # a faint top light on the body
    shade = Image.new("L", (W, W), 0)
    ImageDraw.Draw(shade).rounded_rectangle((0, 0, W - 1, W - 1), radius=r, outline=60, width=int(W * 0.006))
    shade = shade.filter(ImageFilter.GaussianBlur(W * 0.004))
    top = Image.linear_gradient("L").rotate(180).resize((W, W))
    body.paste((255, 255, 255, 255), (0, 0), ImageChops.multiply(shade, top))
    inset = int(W * 0.09)
    d.rounded_rectangle((inset, inset, W - inset, W - inset), radius=int(W * 0.02), fill=(4, 4, 6, 255))
    s_in = int(W * 0.115)
    body.paste(scr.resize((W - 2 * s_in, W - 2 * s_in), Image.LANCZOS), (s_in, s_in))
    return body.resize((size, size), Image.LANCZOS)


def glow_of(img, radius, strength):
    """The screen's light spilling onto what's around it."""
    g = img.convert("RGB").filter(ImageFilter.GaussianBlur(radius))
    return g.point(lambda v: int(v * strength))


def with_glow(canvas, item, xy, radius, strength):
    pad = radius * 3
    big = Image.new("RGB", (item.width + 2 * pad, item.height + 2 * pad), (0, 0, 0))
    big.paste(item.convert("RGB"), (pad, pad), item)
    g = glow_of(big, radius, strength)
    layer = Image.new("RGB", canvas.size, (0, 0, 0))
    layer.paste(g, (xy[0] - pad, xy[1] - pad))
    canvas.paste(ImageChops.add(canvas.convert("RGB"), layer))
    canvas.paste(item, xy, item)


def text(d, xy, s, f, fill, anchor="la"):
    d.text(xy, s, font=f, fill=fill, anchor=anchor)


# ---------- the mark: the frame, lit ----------

def mark_png(size, tile=True):
    S = 4
    W = size * S
    col = Image.new("RGB", (64, 64))
    px = col.load()
    for y in range(64):
        for x in range(64):
            t = (math.atan2(y - 31.5, x - 31.5) / (2 * math.pi) + 0.12) % 1
            k = 0.5 - 0.5 * math.cos(2 * math.pi * t)
            px[x, y] = tuple(round(a + (b - a) * k) for a, b in zip(NEON_A, NEON_B))
    col = col.resize((W, W), Image.BILINEAR)
    m = Image.new("L", (W, W), 0)
    if tile:
        ImageDraw.Draw(m).rounded_rectangle((0, 0, W - 1, W - 1), radius=int(W * 0.2), fill=255)
    else:
        m = Image.new("L", (W, W), 255)
    line = Image.new("L", (W, W), 0)
    inset, width = int(W * 0.245), max(2, int(W * 0.062))
    ImageDraw.Draw(line).rectangle((inset, inset, W - inset, W - inset), outline=255, width=width)
    lit = Image.new("RGB", (W, W))
    for r, k in ((W * 0.016, 1.0), (W * 0.05, 0.8), (W * 0.11, 0.5)):
        h = line.filter(ImageFilter.GaussianBlur(r)).point(lambda v, k=k: min(255, int(v * k * 1.9)))
        lit = ImageChops.lighter(lit, Image.composite(col, Image.new("RGB", (W, W)), h))
    lit = ImageChops.lighter(lit, Image.composite(col, Image.new("RGB", (W, W)), line))
    out = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    out.paste(NIGHT + (255,) if tile else (0, 0, 0, 0), (0, 0), m)
    a = ImageChops.multiply(lit.convert("L").point(lambda v: min(255, v * 2)), m)
    out.paste(lit, (0, 0), a)
    return out.resize((size, size), Image.LANCZOS)


MARK_SVG = """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256" role="img" aria-label="Lumos">
<title>Lumos</title>
<defs>
  <linearGradient id="l" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#FF1428"/><stop offset="1" stop-color="#FF3CA0"/></linearGradient>
  <filter id="g" x="-50%" y="-50%" width="200%" height="200%"><feGaussianBlur stdDeviation="9"/></filter>
</defs>
<rect width="256" height="256" rx="52" fill="#0A0A0D"/>
<rect x="63" y="63" width="130" height="130" fill="none" stroke="url(#l)" stroke-width="16" filter="url(#g)" opacity="0.9"/>
<rect x="63" y="63" width="130" height="130" fill="none" stroke="url(#l)" stroke-width="12"/>
</svg>
"""

# ---------- pictures ----------

def banner(w, h, path, wm_h, tagline_size):
    c = Image.new("RGB", (w, h), NIGHT)
    d = ImageDraw.Draw(c)
    # the cube on the right, lit; the words on the left
    size = int(h * 0.62)
    cb = cube(size, screen("rest"))
    x, y = int(w * 0.66) - size // 2, (h - size) // 2 - int(h * 0.02)
    with_glow(c, cb, (x, y), int(size * 0.18), 0.55)
    # a faint reflection under it
    refl = cb.transpose(Image.FLIP_TOP_BOTTOM).crop((0, 0, size, int(size * 0.35)))
    fade = Image.linear_gradient("L").resize(refl.size).point(lambda v: int((255 - v) * 0.16))
    c.paste(refl, (x, y + size + int(h * 0.02)), ImageChops.multiply(refl.getchannel("A"), fade))
    wm = wordmark(wm_h)
    lx = int(w * 0.11)
    c.paste(wm, (lx, int(h * 0.34)), wm)
    d.text((lx + 4, int(h * 0.34) + wm_h + int(h * 0.06)), "A light for your desk.", font=mono(tagline_size), fill=GREY)
    d.text((lx + 4, int(h * 0.34) + wm_h + int(h * 0.06) + int(tagline_size * 1.7)), "On air when you are.", font=mono(tagline_size), fill=DIM)
    c.save(path, quality=92)


def board_frame(title, w=2400, h=1500):
    c = Image.new("RGB", (w, h), NIGHT)
    d = ImageDraw.Draw(c)
    wm = wordmark(56)
    c.paste(wm, (120, 96), wm)
    d.text((w - 120, 118), title.upper(), font=mono(26, "SemiBold"), fill=DIM, anchor="ra")
    d.line((120, 200, w - 120, 200), fill=HAIRLINE, width=2)
    return c, d


def board_logo(path):
    c, d = board_frame("Logo")
    # the wordmark, large, on night and on paper
    wm = wordmark(150)
    c.paste(wm, (220, 420), wm)
    paper = Image.new("RGB", (1000, 560), PAPER)
    pw = wordmark(110, (14, 14, 18))
    paper.paste(pw, ((1000 - pw.width) // 2, (560 - pw.height) // 2), pw)
    c.paste(paper, (1260, 300))
    d.text((220, 700), "The wordmark, set in Runiga,", font=mono(28), fill=GREY)
    d.text((220, 744), "a high-contrast display serif.", font=mono(28), fill=GREY)
    d.text((220, 800), "Paper on night, or ink on paper.", font=mono(28), fill=DIM)
    d.text((220, 844), "Never in the light's colours.", font=mono(28), fill=DIM)
    # the mark, at sizes
    x = 220
    for s in (240, 120, 64, 32):
        m = mark_png(s)
        c.paste(m, (x, 1000 + (240 - s) // 2), m)
        x += s + 70
    d.text((220, 1290), "The mark: the cube's frame, lit. App icon, tray, favicon.", font=mono(28), fill=GREY)
    # clear space
    d.text((1260, 1000), "Clear space", font=mono(28, "SemiBold"), fill=PAPER)
    d.text((1260, 1050), "Leave the height of the \"L\" around the wordmark,", font=mono(26), fill=GREY)
    d.text((1260, 1090), "and a quarter of the mark around the mark.", font=mono(26), fill=GREY)
    d.text((1260, 1160), "Don't add glow, outline or a second colour to the", font=mono(26), fill=DIM)
    d.text((1260, 1200), "wordmark: the light belongs to the frame.", font=mono(26), fill=DIM)
    c.save(path, quality=92)


COLOURS = [
    ("Night", NIGHT, "page"), ("Surface", SURFACE, "fields, raised"), ("Hairline", HAIRLINE, "dividers, edges"),
    ("Paper", PAPER, "text, chosen controls"), ("Grey", GREY, "labels"), ("Dim", DIM, "hints, captions"),
    ("Neon red", NEON_A, "the light, from"), ("Neon pink", NEON_B, "the light, to"), ("On air", (255, 40, 30), "on air panel"),
    ("Ink", (30, 4, 4), "on air letters"), ("Amber", (255, 176, 60), "muted"), ("Violet", (150, 120, 255), "deafened"),
]


def board_colour(path):
    c, d = board_frame("Light and colour")
    cw, ch, gx, gy = 470, 210, 40, 140
    for i, (name, rgb, role) in enumerate(COLOURS):
        col, row = i % 4, i // 4
        x, y = 220 + col * (cw + gx), 290 + row * (ch + gy)
        d.rounded_rectangle((x, y, x + cw, y + ch), radius=18, fill=rgb, outline=HAIRLINE if rgb[0] < 40 else None, width=2)
        d.text((x, y + ch + 22), name, font=mono(28, "SemiBold"), fill=PAPER)
        d.text((x, y + ch + 62), "#%02X%02X%02X · %s" % (rgb + (role,)), font=mono(22), fill=DIM)
    d.text((220, 1420), "One light. Colour lives in the cube's frame, its preview and the swatches; every control is paper on night.", font=mono(26), fill=GREY, anchor="ls")
    c.save(path, quality=92)


def board_type(path):
    c, d = board_frame("Type")
    wm = wordmark(170)
    c.paste(wm, (220, 290), wm)
    if os.path.exists(RUNIGA):  # a specimen: the section names, and the alphabet
        x = 1100
        for word in ("Light", "Weather", "On air"):
            t = runiga_text(word, 62)
            c.paste(t, (x, 330), t)
            x += t.width + 70
        t = runiga_text("Aa Bb Cc Dd Ee Ff Gg Hh Ii Jj Kk", 46, GREY)
        c.paste(t, (1100, 450), t)
    d.text((220, 600), "Runiga  ·  the wordmark and section names, as outlines", font=mono(28), fill=GREY)
    d.line((220, 690, 2180, 690), fill=HAIRLINE, width=2)
    d.text((220, 760), "JetBrains Mono", font=mono(96, "SemiBold"), fill=PAPER)
    d.text((220, 900), "Everything else: the cube's screens, labels, settings, numbers.", font=mono(28), fill=GREY)
    y = 1010
    for w_name, size, sample in (("ExtraBold", 64, "ON AIR"), ("SemiBold", 64, "6h 40m"), ("Medium", 40, "24°  Clear  feels 23°"), ("Medium", 26, "A program using the microphone puts me on air")):
        d.text((220, y), sample, font=mono(size, w_name), fill=PAPER)
        d.text((2180, y + size * 0.55), f"{w_name} {size}", font=mono(22), fill=DIM, anchor="rm")
        y += size + 48
    c.save(path, quality=92)


def board_screens(path):
    c, d = board_frame("The cube")
    names = [("rest", "At rest", "time at the PC, the weather"), ("air", "On air", "a microphone, or live in voice"),
             ("muted", "Muted", "in a call, not heard"), ("deaf", "Deafened", "in a call, not listening"),
             ("message", "Message", "who wrote, for 7 seconds"), ("standby", "PC off", "the cube's own clock")]
    size = 440
    for i, (n, title, sub) in enumerate(names):
        col, row = i % 3, i // 3
        x, y = 300 + col * (size + 250), 270 + row * (size + 170)
        cb = cube(size, screen(n))
        with_glow(c, cb, (x, y), 60, 0.35)
        d.text((x, y + size + 26), title, font=mono(30, "SemiBold"), fill=PAPER)
        d.text((x, y + size + 70), sub, font=mono(24), fill=DIM)
    c.save(path, quality=92)


if __name__ == "__main__":
    os.makedirs(os.path.join(HERE, "boards"), exist_ok=True)
    os.makedirs(os.path.join(HERE, "screens"), exist_ok=True)
    for n in ("rest", "air", "muted", "deaf", "message", "standby", "rest-ember", "rest-dusk", "rest-white"):
        screen(n).resize((480, 480), Image.NEAREST).save(os.path.join(HERE, "screens", n + ".png"))
    banner(2560, 800, os.path.join(HERE, "banner.jpg"), 150, 40)
    banner(1280, 640, os.path.join(HERE, "social.jpg"), 96, 26)
    open(os.path.join(HERE, "mark.svg"), "w", newline="\n").write(MARK_SVG)
    mark_png(512).save(os.path.join(HERE, "mark-512.png"))
    mark_png(180).save(os.path.join(HERE, "apple-touch-icon.png"))
    mark_png(32).save(os.path.join(HERE, "favicon-32.png"))
    if os.path.exists(RUNIGA):  # (the large pictures others build from, without the font)
        wordmark(400, (14, 14, 18)).save(os.path.join(HERE, "wordmark.png"))
        wordmark(400).save(os.path.join(HERE, "wordmark-light.png"))
    board_logo(os.path.join(HERE, "boards", "1-logo.jpg"))
    board_colour(os.path.join(HERE, "boards", "2-colour.jpg"))
    board_type(os.path.join(HERE, "boards", "3-type.jpg"))
    board_screens(os.path.join(HERE, "boards", "4-cube.jpg"))
    print("ok")
