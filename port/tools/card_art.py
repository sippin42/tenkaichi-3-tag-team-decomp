#!/usr/bin/env python3
"""The shop's card (port/tbo/ui/kit_card.png, part menus12): a box rounded all round, made for the port.

The owner (2026-11-29, integration 12): the shop's cards "sin el corte de la izquierda ... una textura totalmente
redonda o una textura nueva que sea mejor y que pegue mejor con todo". The game's Versus Menu window the cards used has
its left side cut; this is a new piece in the kit's way (port/tbo/ui/kit_window.png: a dark outline, a light frame,
the inside), drawn by the screens as a box (src/menu/port_screen.c Ps_Panel: the corners keep their shape, the sides and
the middle stretch).

The inside is GREY (red = green = blue, lighter at the top): the renderer gives it the shop's colour when it reads the
picture (port/src/gs/gs_draw.c, tbo_texture: the grey's value scales the look's colour; BT3_SHOP_LOOK picks the look),
so one picture serves every look. The frame is not grey (a cold silver) and stays as drawn.

    python3 port/tools/card_art.py            (writes port/tbo/ui/kit_card.png; then python3 port/tools/tbo_sizes.py)

Pure Python (zlib only), 4 x 4 samples a pixel for the round edges.
"""
import math
import pathlib
import struct
import sys
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
OUT = ROOT / "port/tbo/ui/kit_card.png"
W = H = 160          # the picture; its corner that keeps its shape: 40 (include/menu/tbo_sizes.h)
R = 30.0             # the round corners' radius
OUTLINE = 3.0        # the dark outline
FRAME = 5.5          # the light frame inside it
INNER = 1.5          # a thin dark line between the frame and the inside
SS = 4


def lerp(a, b, t):
    return a + (b - a) * t


def inside_dist(x, y):
    """Distance from (x, y) to the rounded box's edge, positive inside."""
    cx, cy = W / 2.0, H / 2.0
    qx = abs(x - cx) - (W / 2.0 - R)
    qy = abs(y - cy) - (H / 2.0 - R)
    out = math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - R
    return -out


def colour(x, y):
    d = inside_dist(x, y)
    if d < 0.0:
        return None
    t = y / H
    if d < OUTLINE:
        return (14, 16, 24)
    if d < OUTLINE + FRAME:
        # a cold silver, light at the top and darker at the bottom, a little lighter towards its inner edge
        k = (d - OUTLINE) / FRAME
        top, bottom = (226, 233, 244), (112, 122, 140)
        c = [lerp(top[i], bottom[i], t) for i in range(3)]
        c = [v + (1.0 - abs(k - 0.4) * 1.6) * 14.0 for v in c]
        return tuple(int(max(0, min(255, round(v)))) for v in c)
    if d < OUTLINE + FRAME + INNER:
        return (22, 26, 38)
    # the inside: grey, lighter at the top (the renderer colours it), a soft light band under the top edge
    v = lerp(178.0, 110.0, t)
    if d < OUTLINE + FRAME + INNER + 6.0 and y < H * 0.5:
        v += 10.0 * (1.0 - (d - OUTLINE - FRAME - INNER) / 6.0)
    g = int(max(0, min(255, round(v))))
    return (g, g, g)


def main():
    rows = []
    for py in range(H):
        row = bytearray([0])
        for px in range(W):
            acc = [0.0, 0.0, 0.0]
            n = 0
            samples = []
            for sy in range(SS):
                for sx in range(SS):
                    c = colour(px + (sx + 0.5) / SS, py + (sy + 0.5) / SS)
                    if c is not None:
                        samples.append(c)
            n = len(samples)
            if n == 0:
                row += bytes((0, 0, 0, 0))
                continue
            # the colour of the pixel's centre (keeps the inside exactly grey), the coverage as its alpha
            c = colour(px + 0.5, py + 0.5)
            if c is None:
                c = samples[len(samples) // 2]
            if c[0] != c[1] or c[1] != c[2]:
                for s in samples:
                    for i in range(3):
                        acc[i] += s[i]
                c = tuple(int(round(acc[i] / n)) for i in range(3))
                if c[0] == c[1] == c[2]:
                    c = (c[0], c[1], min(255, c[2] + 1))  # (the frame never reads as the grey inside)
            a = int(round(255.0 * n / (SS * SS)))
            row += bytes((c[0], c[1], c[2], a))
        rows.append(bytes(row))
    raw = b"".join(rows)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    OUT.write_bytes(png)
    print(f"{OUT.relative_to(ROOT)}: {W} x {H}")


if __name__ == "__main__":
    sys.exit(main())
