"""Draws the PSPReader logo and the XMB assets from it.

The logo is a wooden bookshelf holding a row of colored books, with the
"PSPReader" wordmark across the spines. The second P of "PSP" and the R of
"Reader" share one glyph: an R whose stem and bowl are the P.

Usage:  python tools/make_logo.py            (run from the repo root)
Writes: assets/logo.png (master), ICON0.PNG (144x80), PIC1.PNG (480x272)
"""

import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = os.path.join(ROOT, "fonts", "Inter-Bold.ttf")

# Design space: everything below is in these units, scaled on output.
DW, DH = 600, 297
CABINET_BOTTOM = 287  # the cupboard below the shelf is half its old height

WOOD = (139, 90, 47)
WOOD_DARK = (94, 59, 46)
WOOD_LIGHT = (176, 124, 74)
INK = (24, 22, 26)
PAPER = (255, 255, 255)

# (color, left, width, top) for each book, matching the sketch's order.
BOOKS = [
    ((228, 30, 37), 66, 54, 92),    # red
    ((0, 80, 225), 120, 52, 112),   # blue
    ((0, 128, 82), 172, 58, 66),    # green
    ((130, 212, 250), 230, 36, 118),  # light blue
    ((164, 226, 36), 266, 64, 96),  # lime
    ((178, 22, 98), 330, 66, 72),   # magenta
    ((100, 0, 130), 396, 60, 108),  # purple
    ((255, 198, 128), 456, 70, 62),  # peach
]
BOOK_BOTTOM = 236
LEG_REACH = 0.10  # how far the R's leg reaches past the P's bowl (x width)
LEG_GAP = 4.5     # paper channel between the R's leg and the P (design units)


def shade(c, f):
    """Lighten (f > 1) or darken (f < 1) an RGB color."""
    if f >= 1:
        return tuple(int(v + (255 - v) * (f - 1)) for v in c)
    return tuple(int(v * f) for v in c)


def draw_shelf(d, s):
    """Posts, books, shelf plank and the cabinet below (scale s)."""
    def R(x0, y0, x1, y1):
        return [x0 * s, y0 * s, x1 * s, y1 * s]

    # Dark wood back panel behind the books, and the (short) cupboard below
    # the shelf, drawn as one piece with horizontal grain.
    d.rounded_rectangle(R(48, 40, 552, CABINET_BOTTOM), radius=6 * s,
                        fill=WOOD_DARK)
    grain = shade(WOOD_DARK, 0.82)
    for y in (64, 100, 136, 172, 208, 266):
        d.line(R(64, y, 536, y), fill=grain, width=int(3 * s))

    # Books.
    for color, x, w, top in BOOKS:
        x0, x1 = x + 2, x + w - 2
        d.rounded_rectangle(R(x0, top, x1, BOOK_BOTTOM), radius=8 * s,
                            fill=color)
        # Spine bands near the top and bottom, and a soft highlight.
        band = shade(color, 0.78)
        d.rectangle(R(x0, top + 14, x1, top + 20), fill=band)
        d.rectangle(R(x0, BOOK_BOTTOM - 22, x1, BOOK_BOTTOM - 16), fill=band)
        d.rounded_rectangle(R(x0 + 5, top + 26, x0 + 11, BOOK_BOTTOM - 30),
                            radius=3 * s, fill=shade(color, 1.28))

    # Shelf plank the books stand on.
    d.rounded_rectangle(R(40, 234, 560, 250), radius=4 * s, fill=WOOD)
    d.rectangle(R(44, 236, 556, 239), fill=WOOD_LIGHT)

    # Side posts, taller than the books.
    for x in (36, 548):
        d.rounded_rectangle(R(x, 30, x + 16, CABINET_BOTTOM + 4),
                            radius=6 * s, fill=WOOD)
        d.rectangle(R(x + 3, 36, x + 6, CABINET_BOTTOM - 2), fill=WOOD_LIGHT)

    # Top of the bookcase: a plank like the shelf, overhanging the posts.
    d.rounded_rectangle(R(28, 22, 572, 40), radius=5 * s, fill=WOOD)
    d.rectangle(R(32, 24, 568, 27), fill=WOOD_LIGHT)


def draw_wordmark(img, s, center_y=170, span=440, outline=7, gap=LEG_GAP):
    """Draws "PS" + P/R ligature + "eader" centered on the shelf."""
    cap = 100  # first guess at the font size, refined below
    for _ in range(2):
        font = ImageFont.truetype(FONT, int(cap * s))
        parts, total = layout(font, s)
        cap = cap * span * s / total
    font = ImageFont.truetype(FONT, int(cap * s))
    parts, total = layout(font, s)

    ascent = font.getbbox("P")  # (l, t, r, b) of a cap
    cap_h = ascent[3] - ascent[1]
    x = (DW * s - total) / 2
    y = center_y * s - cap_h / 2 - ascent[1]

    # Outline pass first (white), then ink, so outlines never cover ink.
    fat = max(1, int(2.2 * s))  # thickens Inter Bold toward a marker stroke
    for color, stroke in ((PAPER, fat + int(outline * s)), (INK, fat)):
        layer = ImageDraw.Draw(img)
        cx = x
        for kind, text, adv, extra in parts:
            layer.text((cx, y), text, font=font, fill=color,
                       stroke_width=stroke, stroke_fill=color)
            if kind == "lig":
                leg(layer, font, cx, y, stroke, color, fat + gap * s / 2)
            cx += adv + extra


def layout(font, s):
    """Splits the wordmark into runs and returns (parts, total width)."""
    parts = []
    gap = -2 * s  # slightly tight tracking, like hand lettering
    for kind, text in (("txt", "PS"), ("lig", "P"), ("txt", "eader")):
        adv = font.getlength(text)
        # The ligature's leg sticks out past the P's bowl.
        extra = (font.getbbox("P")[2] - font.getbbox("P")[0]) * \
            (LEG_REACH + 0.04) if kind == "lig" else 0
        parts.append((kind, text, adv, extra + gap))
    total = sum(a + e for _, _, a, e in parts) - gap
    return parts, total


def leg(d, font, x, y, stroke, color, clear):
    """Adds the R's diagonal leg to a P drawn at (x, y).

    The leg does not touch the P: its top edge runs parallel to the
    underside of the bowl and its left corner sits right of the stem, each
    `clear` past the P's (thickened) ink on both sides, leaving a channel.
    """
    l, t, r, b = font.getbbox("P")
    w = r - l
    stem = w * 0.36  # Inter Bold's stem is about a third of the P's width
    bowl_y, stem_r = p_metrics(font)
    top_l = x + stem_r + 2 * clear
    bot_r = x + r + w * LEG_REACH
    y0 = y + bowl_y + 2 * clear
    y1 = y + b
    pts = [(top_l, y0), (top_l + stem, y0), (bot_r, y1),
           (bot_r - stem * 1.08, y1)]
    d.polygon(pts, fill=color)
    if stroke:
        d.line(pts + [pts[0]], fill=color, width=int(stroke * 2),
               joint="curve")


def p_metrics(font):
    """(underside of the P's bowl, right edge of its stem), in the same
    coordinates as font.getbbox("P")."""
    l, t, r, b = font.getbbox("P")
    im = Image.new("L", (r + 2, b + 2), 0)
    ImageDraw.Draw(im).text((0, 0), "P", font=font, fill=255)
    col = int(l + (r - l) * 0.6)  # through the bowl, clear of the stem
    rows = [yy for yy in range(t, b + 1) if im.getpixel((col, yy)) > 128]
    bowl = max(rows) if rows else t + (b - t) * 0.6
    row = b - 2  # near the baseline only the stem is inked
    cols = [xx for xx in range(l, r + 1) if im.getpixel((xx, row)) > 128]
    stem_r = max(cols) if cols else l + (r - l) * 0.33
    return bowl, stem_r


def render(scale, gap=LEG_GAP):
    img = Image.new("RGBA", (int(DW * scale), int(DH * scale)), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    draw_shelf(d, scale)
    draw_wordmark(img, scale, gap=gap)
    return img


def fit(img, w, h):
    """Scales img into a w x h transparent canvas, keeping its aspect."""
    k = min(w / img.width, h / img.height)
    small = img.resize((round(img.width * k), round(img.height * k)),
                       Image.LANCZOS)
    out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    out.paste(small, ((w - small.width) // 2, (h - small.height) // 2), small)
    return out


def background(logo):
    """XMB backdrop: warm reading-room gradient with a soft logo glow."""
    W, H = 480, 272
    bg = Image.new("RGBA", (W, H))
    top, bottom = (58, 40, 30), (22, 15, 12)
    px = bg.load()
    for yy in range(H):
        t = yy / (H - 1)
        c = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3))
        for xx in range(W):
            # Lamp-light vignette from the upper right.
            dx, dy = (xx - 360) / 360, (yy - 60) / 260
            glow = max(0.0, 1 - (dx * dx + dy * dy)) * 26
            px[xx, yy] = tuple(min(255, int(v + glow)) for v in c) + (255,)
    mark = fit(logo, 250, 142)
    shadow = Image.new("RGBA", mark.size, (0, 0, 0, 0))
    shadow.putalpha(mark.getchannel("A").point(lambda a: a * 0.55))
    shadow = shadow.filter(ImageFilter.GaussianBlur(6))
    bx, by = W - mark.width - 22, H - mark.height - 28
    bg.alpha_composite(shadow, (bx + 4, by + 6))
    bg.alpha_composite(mark, (bx, by))
    return bg.convert("RGB")


def main():
    os.makedirs(os.path.join(ROOT, "assets"), exist_ok=True)
    big = render(4)  # 2400 x 1360 master, downsampled for smooth edges
    big.resize((1200, 680), Image.LANCZOS).save(
        os.path.join(ROOT, "assets", "logo.png"))
    # At icon size the channel needs to be wider to survive downscaling.
    fit(render(4, gap=LEG_GAP * 1.7), 144, 80).save(
        os.path.join(ROOT, "ICON0.PNG"))
    background(big).save(os.path.join(ROOT, "PIC1.PNG"))
    # Small in-app version for the library splash (loaded at runtime).
    fit(render(4, gap=LEG_GAP * 1.25), 240, 136).save(
        os.path.join(ROOT, "assets", "logo_small.png"))
    print("wrote assets/logo.png, assets/logo_small.png, ICON0.PNG, PIC1.PNG")


if __name__ == "__main__":
    sys.exit(main())
