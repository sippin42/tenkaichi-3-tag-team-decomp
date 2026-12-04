#!/usr/bin/env python3
"""(part tv15) The TV's star (port/tbo/ui/star.png, 128 x 128 RGBA): a five-pointed gold star in the style of the online
ranks (ranks_hd.png): a thick dark outline, a gradient fill, a light on top, transparent around it. Original, drawn here
(no third-party art):  python3 port/tools/star_art.py"""
import math
import pathlib
from PIL import Image, ImageDraw, ImageFilter

OUT = pathlib.Path(__file__).resolve().parents[1] / "tbo/ui/star.png"
S = 512  # drawn at 4x, then made smaller (smooth edges)


def star(cx, cy, r_out, r_in):
    pts = []
    for k in range(10):
        a = -math.pi / 2 + k * math.pi / 5
        r = r_out if k % 2 == 0 else r_in
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
outline = Image.new("L", (S, S), 0)
ImageDraw.Draw(outline).polygon(star(S / 2, S / 2 + 14, 224, 98), fill=255)
outline = outline.filter(ImageFilter.MaxFilter(9))
img.paste((40, 22, 6, 255), (0, 0), outline)
fill = Image.new("L", (S, S), 0)
ImageDraw.Draw(fill).polygon(star(S / 2, S / 2 + 14, 200, 86), fill=255)
grad = Image.new("RGBA", (S, S))
gd = ImageDraw.Draw(grad)
for y in range(S):
    t = y / S
    r, g, b = int(255), int(232 - 110 * t), int(90 - 70 * t)
    gd.line([(0, y), (S, y)], fill=(r, max(g, 0), max(b, 0), 255))
img.paste(grad, (0, 0), fill)
hl = Image.new("L", (S, S), 0)
ImageDraw.Draw(hl).polygon(star(S / 2, S / 2 - 4, 120, 50), fill=110)
hl = hl.filter(ImageFilter.GaussianBlur(14))
img.paste((255, 255, 230, 255), (0, 0), hl.point(lambda v: v))
img = img.resize((128, 128), Image.LANCZOS)
img.save(OUT)
print(OUT, img.size)
