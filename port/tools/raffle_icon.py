#!/usr/bin/env python3
"""(part sorteo15) The weekly draw's golden coupon: port/tbo/ui/raffle.png (256 x 256 RGBA), the online menu's icon next to
the draw number (src/menu/online_raffle.c, TBO_RAFFLE). Original art drawn here with PIL (the owner chose the mock's
golden coupon, SORTEO_SEMANAL_ESPECIFICACION.md decision 8: the game has no ticket of its own), in the style of the
online ranks and the TV icon: a thick dark outline, a gold gradient, a gloss on top and a light glow around it.

The glow is never cut (the owner's fix of the TV icon): the drawing sits inside a margin larger than the glow's reach
(outline + spread + 3 sigma of the blur), and the script checks that the canvas' border is alpha 0 at 256 px and in the
smaller copies the renderer makes (gs_draw.c tbo_upload halves by 2 x 2 averages).

Usage: python3 port/tools/raffle_icon.py [OUT.png]    (default port/tbo/ui/raffle.png; prints the edge checks as JSON)
"""
import json
import pathlib
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = pathlib.Path(__file__).resolve().parents[2]
S = 4
C = 256 * S
GLOW_SPREAD, GLOW_BLUR = 7 * S, 6 * S
OUTLINE = 7 * S
REACH = OUTLINE + GLOW_SPREAD + 3 * GLOW_BLUR
MARGIN = REACH + 6 * S
D = C - 2 * MARGIN
DARK = (40, 22, 6)


def P(fx, fy=None):
    if fy is None:
        return MARGIN + fx * D
    return (MARGIN + fx * D, MARGIN + fy * D)


def m_new():
    return Image.new("L", (C, C), 0)


def grad(size, top, bottom, y0, y1):
    col = Image.new("RGBA", (1, size[1]))
    px = col.load()
    for y in range(size[1]):
        t = min(1.0, max(0.0, (y - y0) / max(1, (y1 - y0))))
        px[0, y] = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
    return col.resize(size, Image.NEAREST)


def fill(mask, top, bottom, y0, y1):
    out = Image.new("RGBA", mask.size, (0, 0, 0, 0))
    out.paste(grad(mask.size, top, bottom, y0, y1), (0, 0), mask)
    return out


def solid(mask, colour):
    layer = Image.new("RGBA", mask.size, colour + (0,))
    layer.putalpha(mask)
    return layer


def grow(mask, r):
    while r > 0:
        k = min(r, 8)
        mask = mask.filter(ImageFilter.MaxFilter(k * 2 + 1))
        r -= k
    return mask


def halo(mask, colour):
    m = grow(mask, GLOW_SPREAD).filter(ImageFilter.GaussianBlur(GLOW_BLUR))
    h = Image.new("RGBA", mask.size, colour + (0,))
    h.putalpha(m.point(lambda a: int(a * 0.85)))
    return h


def gloss(mask, box):
    g = Image.new("L", mask.size, 0)
    d = ImageDraw.Draw(g)
    x0, y0, x1, y1 = box
    d.ellipse((x0 - (x1 - x0) * 0.15, y0 - (y1 - y0) * 0.95, x1 + (x1 - x0) * 0.15, y0 + (y1 - y0) * 0.42), fill=105)
    g = ImageChops.multiply(g, mask).filter(ImageFilter.GaussianBlur(6 * S))
    w = Image.new("RGBA", mask.size, (255, 255, 255, 0))
    w.putalpha(g)
    return w


def star(d, cx, cy, r, inner=0.45):
    import math
    pts = []
    for k in range(10):
        a = -math.pi / 2 + k * math.pi / 5
        rr = r if k % 2 == 0 else r * inner
        pts.append((cx + rr * math.cos(a), cy + rr * math.sin(a)))
    d.polygon(pts, fill=255)


def coupon():
    # the ticket: a wide rounded body with a round notch in the middle of each short side, a dashed tear line
    body = m_new()
    d = ImageDraw.Draw(body)
    box = (*P(0.06, 0.22), *P(0.94, 0.78))
    d.rounded_rectangle(box, radius=int(D * 0.07), fill=255)
    notch = int(D * 0.09)
    for x in (P(0.06), P(0.94)):
        d.ellipse((x - notch, P(0.5) - notch, x + notch, P(0.5) + notch), fill=0)
    inner = m_new()
    di = ImageDraw.Draw(inner)
    ibox = (*P(0.135, 0.30), *P(0.865, 0.70))
    di.rounded_rectangle(ibox, radius=int(D * 0.04), fill=255)
    inner = ImageChops.multiply(inner, body)
    tear = m_new()
    dt = ImageDraw.Draw(tear)
    x = P(0.66)
    y = P(0.25)
    while y < P(0.75):
        dt.rounded_rectangle((x - D * 0.018, y, x + D * 0.018, y + D * 0.05), radius=int(D * 0.012), fill=255)
        y += D * 0.085
    tear = ImageChops.multiply(tear, body)
    st = m_new()
    star(ImageDraw.Draw(st), P(0.38), P(0.50), D * 0.15)
    st2 = m_new()
    star(ImageDraw.Draw(st2), P(0.80), P(0.50), D * 0.07)
    layers = [
        halo(body, (255, 226, 110)),
        solid(grow(body, OUTLINE), DARK),
        fill(body, (255, 236, 140), (214, 140, 18), box[1], box[3]),
        solid(grow(inner, 2 * S), (176, 104, 10)),
        fill(inner, (255, 214, 72), (232, 156, 24), ibox[1], ibox[3]),
        solid(tear, (150, 84, 8)),
        solid(grow(st, 3 * S), DARK),
        fill(st, (255, 255, 230), (255, 214, 90), P(0.35), P(0.65)),
        solid(grow(st2, 2 * S), DARK),
        fill(st2, (255, 255, 230), (255, 214, 90), P(0.43), P(0.57)),
        gloss(body, box),
    ]
    im = Image.new("RGBA", (C, C), (0, 0, 0, 0))
    for layer in layers:
        im = Image.alpha_composite(im, layer)
    return im.resize((256, 256), Image.LANCZOS)


def edge_report(im):
    a = im.getchannel("A")
    w, h = a.size

    def mx(b):
        return max(a.crop(b).tobytes())
    k = 4 if w >= 64 else 1  # (a 4-pixel band down to 64 px; the smaller copies: their outermost pixels)
    return {"size": w, "border": max(mx((0, 0, w, k)), mx((0, h - k, w, h)), mx((0, 0, k, h)), mx((w - k, 0, w, h))),
            "bbox_alpha_gt0": a.point(lambda v: 255 if v > 0 else 0).getbbox()}


def main():
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "port/tbo/ui/raffle.png"
    im = coupon()
    im.save(out)
    chain = [im]
    while chain[-1].width > 16:  # (down to 16 px, as the TV icon's check: the menu draws it 20 to 40 page units tall)
        chain.append(chain[-1].resize((chain[-1].width // 2, chain[-1].height // 2), Image.BOX))
    rep = [edge_report(c) for c in chain]
    print(json.dumps({"file": str(out), "margin_px_at_256": MARGIN / S, "glow_reach_px_at_256": REACH / S, "edges": rep}, indent=1))
    if any(r["border"] != 0 for r in rep):
        print("the glow touches the canvas' edge", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
