#!/usr/bin/env python3
"""The online ranks S and D (part 260), which the game does not have: drawn here from a font, nothing of the game's
pictures in them (the game's grades Z, A, B, C are read from the player's disc and drawn as they are; see
src/menu/port_screen.c, Ps_Rank). Python's standard library only (the build image has no Pillow).

What they look like is a FIRST DRAFT, made to sit next to the game's grade letters: a heavy slanted letter, a vertical
gradient (light at the top), a lighter inner edge up and left and a darker one down and right, a dark outline, and
round it a light rim (D, as the game's C, B, A have) or a soft glow (S, as the game's Z has one of its own colour):
S light blue / cyan with an icy glow (the owner's choice), D stone grey (the lowest rank: blue, green, yellow, orange
and red are the game's "-", C, B, A, Z, and cyan is S).

Files:
  port/assets/ranks/rank_s.png, rank_d.png   the masters, 256 x 256 RGBA: one cell of the game's grade strip at four
                                             times its size (the letter where the game's letters sit in their 64 x 64
                                             cells: to the left, rim from x 2 to about 46, y 0 to 59)
  port/tbo/ui/ranks_sd.png                   what the port draws (tbo/ui/ranks_sd.png next to the program), 128 x 128
                                             RGBA: the 64 x 64 S at (0, 0) and D at (64, 0), the 32 x 32 S at (0, 96)
                                             and D at (32, 96); the rest transparent (the empty band y 64..95 keeps
                                             the big letters and the small ones from bleeding into each other when the
                                             picture is drawn smaller). Any size with this layout works (e.g.
                                             256 x 256): the port reads it in proportions.

Usage (python3, e.g. in the build image):
  python3 port/tools/rank_art.py             draw the masters from the font, then the texture
  python3 port/tools/rank_art.py --compose   only the texture, from the masters as they are (masters redrawn by hand:
                                             square PNGs, 8-bit RGBA or RGB, not interlaced)
  python3 port/tools/rank_art.py --font F    another TrueType font (default DejaVu Sans Condensed Bold,
                                             port/third_party/fonts/dejavu, its licence there)
Then python3 port/tools/tbo_sizes.py if the texture's size changed.
"""
import argparse
import math
import pathlib
import struct
import sys
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
MASTERS = ROOT / "port/assets/ranks"
TEXTURE = ROOT / "port/tbo/ui/ranks_sd.png"
TEXTURE_HD = ROOT / "port/tbo/ui/ranks_hd.png"  # (part menus12) the six ranks Z S A B C D, 256 x 256 cells in a row
FONT = ROOT / "port/third_party/fonts/dejavu/DejaVuSansCondensed-Bold.ttf"

K = 16         # drawn at 16 times a 64-pixel cell (1024 x 1024), then made smaller (16 x 16 samples a pixel)
CELL = 64 * K
MASTER = 256   # the masters: 4 times a cell

# Where the letter goes in a 64-pixel cell (the game's letters: rim from x 2 to 45, y 0 to 59), in cell pixels.
FILL_LEFT, FILL_TOP, FILL_H, FILL_W = 6.5, 4.5, 50.0, 29.0
SLANT = 0.21          # the letter leans right by this much of its height
OUTLINE = 2.7         # the dark outline, pixels of a 64 cell
RIM = 1.9             # the light rim round it (D)
GLOW = 4.2            # how far the glow reaches past the outline (S)
BEVEL = 1.4           # the lighter / darker inner edges

STYLES = {
    # (part menus12; the owner: "aumentar la resolucion de la textura del rango ... queda muy mal el icono") the game's
    # four in its colours (red Z with a glow of its own colour; orange A, yellow B, green C with a light rim), redrawn
    # here from the same font as S and D, so all six are sharp at any size (ranks_hd.png). Nothing of the disc's pictures.
    "Z": dict(stops=[(0.00, (255, 226, 206)), (0.28, (255, 128, 96)), (0.60, (232, 40, 36)), (1.00, (140, 6, 14))],
              outline=(52, 4, 6), hi=(255, 255, 255), hi_mix=0.50, lo=(96, 0, 8), lo_mix=0.50,
              glow=(255, 132, 96), glow_alpha=0.95, rim=None),
    "A": dict(stops=[(0.00, (255, 244, 214)), (0.28, (255, 190, 96)), (0.60, (246, 128, 26)), (1.00, (176, 70, 4))],
              outline=(56, 22, 0), hi=(255, 255, 255), hi_mix=0.50, lo=(110, 40, 0), lo_mix=0.50,
              glow=None, rim=((214, 196, 170), (255, 255, 255))),
    "B": dict(stops=[(0.00, (255, 255, 226)), (0.28, (255, 240, 112)), (0.60, (236, 196, 26)), (1.00, (166, 122, 0))],
              outline=(56, 42, 0), hi=(255, 255, 255), hi_mix=0.50, lo=(106, 76, 0), lo_mix=0.50,
              glow=None, rim=((214, 210, 170), (255, 255, 255))),
    "C": dict(stops=[(0.00, (232, 255, 222)), (0.28, (146, 238, 124)), (0.60, (54, 192, 64)), (1.00, (12, 120, 32))],
              outline=(0, 40, 10), hi=(255, 255, 255), hi_mix=0.50, lo=(0, 80, 20), lo_mix=0.50,
              glow=None, rim=((176, 212, 176), (255, 255, 255))),
    # gradient stops top -> bottom, outline, the light inner edge and how much, the dark one, rim or glow
    "S": dict(stops=[(0.00, (232, 255, 255)), (0.28, (138, 232, 255)), (0.60, (48, 180, 246)), (1.00, (16, 100, 204))],
              outline=(8, 24, 60), hi=(255, 255, 255), hi_mix=0.55, lo=(6, 48, 116), lo_mix=0.50,
              glow=(160, 238, 255), glow_alpha=0.95, rim=None),
    "D": dict(stops=[(0.00, (240, 241, 244)), (0.28, (198, 201, 208)), (0.60, (146, 150, 162)), (1.00, (90, 94, 108))],
              outline=(30, 30, 30), hi=(255, 255, 255), hi_mix=0.50, lo=(48, 50, 60), lo_mix=0.50,
              glow=None, rim=((200, 200, 200), (255, 255, 255))),
}


# ------------------------------------------------------------------------------------------------ the font (TrueType)
def glyph_contours(path, ch):
    """The outline of `ch` in `path` (a TrueType font with glyf outlines): contours of (x, y, on-curve) in font units."""
    data = pathlib.Path(path).read_bytes()
    tables = {}
    for i in range(struct.unpack_from(">H", data, 4)[0]):
        tag, _, off, length = struct.unpack_from(">4sIII", data, 12 + 16 * i)
        tables[tag.decode("latin-1")] = off
    if "glyf" not in tables:
        raise SystemExit(f"{path}: no TrueType outlines (glyf)")
    long_loca = struct.unpack_from(">h", data, tables["head"] + 50)[0]
    cmap = tables["cmap"]
    gid = 0
    for i in range(struct.unpack_from(">H", data, cmap + 2)[0]):
        pid, _, off = struct.unpack_from(">HHI", data, cmap + 4 + 8 * i)
        sub = cmap + off
        if pid not in (0, 3) or struct.unpack_from(">H", data, sub)[0] != 4:
            continue
        seg2 = struct.unpack_from(">H", data, sub + 6)[0]
        seg = seg2 // 2
        ends = struct.unpack_from(f">{seg}H", data, sub + 14)
        starts = struct.unpack_from(f">{seg}H", data, sub + 16 + seg2)
        deltas = struct.unpack_from(f">{seg}h", data, sub + 16 + 2 * seg2)
        at = sub + 16 + 3 * seg2
        offsets = struct.unpack_from(f">{seg}H", data, at)
        c = ord(ch)
        for s in range(seg):
            if starts[s] <= c <= ends[s]:
                if offsets[s] == 0:
                    gid = (c + deltas[s]) & 0xFFFF
                else:
                    g = struct.unpack_from(">H", data, at + 2 * s + offsets[s] + 2 * (c - starts[s]))[0]
                    gid = (g + deltas[s]) & 0xFFFF if g else 0
                break
        if gid:
            break
    if not gid:
        raise SystemExit(f"{path}: no '{ch}'")
    loca = tables["loca"]
    start = struct.unpack_from(">I", data, loca + 4 * gid)[0] if long_loca else 2 * struct.unpack_from(">H", data, loca + 2 * gid)[0]
    g = tables["glyf"] + start
    count = struct.unpack_from(">h", data, g)[0]
    if count < 0:
        raise SystemExit(f"{path}: '{ch}' is a composite glyph (not read here)")
    ends = struct.unpack_from(f">{count}H", data, g + 10)
    points = ends[-1] + 1
    p = g + 10 + 2 * count
    p += 2 + struct.unpack_from(">H", data, p)[0]
    flags = []
    while len(flags) < points:
        f = data[p]
        p += 1
        flags.append(f)
        if f & 8:
            flags.extend([f] * data[p])
            p += 1
    coords = []
    for short, same in ((2, 16), (4, 32)):
        v, axis = 0, []
        for f in flags:
            if f & short:
                v += data[p] if f & same else -data[p]
                p += 1
            elif not f & same:
                v += struct.unpack_from(">h", data, p)[0]
                p += 2
            axis.append(v)
        coords.append(axis)
    contours, first = [], 0
    for e in ends:
        contours.append([(coords[0][i], coords[1][i], flags[i] & 1) for i in range(first, e + 1)])
        first = e + 1
    return contours


def flatten(contour, steps=24):
    """A contour of quadratic pieces as a polygon."""
    pts = []
    for i, (x, y, on) in enumerate(contour):
        nx, ny, non = contour[(i + 1) % len(contour)]
        pts.append((x, y, on))
        if not on and not non:
            pts.append(((x + nx) / 2, (y + ny) / 2, 1))
    k = next(i for i, q in enumerate(pts) if q[2])
    pts = pts[k:] + pts[:k]
    out, i, m = [], 0, len(pts)
    while i < m:
        x0, y0, _ = pts[i]
        x1, y1, on1 = pts[(i + 1) % m]
        if on1:
            out.append((x0, y0))
            i += 1
        else:
            x2, y2, _ = pts[(i + 2) % m]
            for s in range(steps):
                t = s / steps
                out.append(((1 - t) ** 2 * x0 + 2 * (1 - t) * t * x1 + t * t * x2, (1 - t) ** 2 * y0 + 2 * (1 - t) * t * y1 + t * t * y2))
            i += 2
    return out


def letter_mask(ch, font):
    """The letter, filled (1 inside, 0 outside, one sample a drawing pixel), slanted, placed in the CELL x CELL drawing
    as the game's letters sit in their cells."""
    polys = [flatten(c) for c in glyph_contours(font, ch)]
    xs = [x for p in polys for x, _ in p]
    ys = [y for p in polys for _, y in p]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    w, h = FILL_W * K, FILL_H * K
    left, top = FILL_LEFT * K, FILL_TOP * K
    edges = []
    for p in polys:
        q = []
        for x, y in p:
            u = (x - x0) / (x1 - x0) * w
            v = (y1 - y) / (y1 - y0) * h
            q.append((left + u + SLANT * (h - v), top + v))
        for i in range(len(q)):
            (ax, ay), (bx, by) = q[i], q[(i + 1) % len(q)]
            if ay != by:
                edges.append((ax, ay, bx, by, 1 if by > ay else -1))
    mask = [bytearray(CELL) for _ in range(CELL)]
    for y in range(CELL):
        yc = y + 0.5
        cross = sorted((ax + (yc - ay) * (bx - ax) / (by - ay), wd) for ax, ay, bx, by, wd in edges
                       if ay <= yc < by or by <= yc < ay)
        wind = 0
        for j in range(len(cross) - 1):
            wind += cross[j][1]
            if wind:
                a = max(0, math.ceil(cross[j][0] - 0.5))
                b = min(CELL, math.ceil(cross[j + 1][0] - 0.5))
                if b > a:
                    mask[y][a:b] = b"\x01" * (b - a)
    return mask


# ------------------------------------------------------------------------------------------------ drawing
INF = 1e20


def _dt1(f):
    """Squared distance along one line (Felzenszwalb and Huttenlocher's lower envelope of parabolas)."""
    n = len(f)
    d, v, z = [0.0] * n, [0] * n, [0.0] * (n + 1)
    k, z[0], z[1] = 0, -INF, INF
    for q in range(1, n):
        s = ((f[q] + q * q) - (f[v[k]] + v[k] * v[k])) / (2 * q - 2 * v[k])
        while s <= z[k]:
            k -= 1
            s = ((f[q] + q * q) - (f[v[k]] + v[k] * v[k])) / (2 * q - 2 * v[k])
        k += 1
        v[k], z[k], z[k + 1] = q, s, INF
    k = 0
    for q in range(n):
        while z[k + 1] < q:
            k += 1
        d[q] = (q - v[k]) ** 2 + f[v[k]]
    return d


def distance(mask):
    """Each drawing pixel's distance to the letter (0 inside)."""
    n = len(mask)
    cols = [_dt1([0.0 if mask[y][x] else INF for y in range(n)]) for x in range(n)]
    return [[math.sqrt(v) for v in _dt1([cols[x][y] for x in range(n)])] for y in range(n)]


def mix(a, b, t):
    return tuple(p + (q - p) * t for p, q in zip(a, b))


def draw_letter(ch, font):
    """The letter in the CELL x CELL drawing: rows of (r, g, b, a) floats, a 0..1."""
    st = STYLES[ch]
    mask = letter_mask(ch, font)
    dist = distance(mask)
    rows = [y for y in range(CELL) if any(mask[y])]
    top, bottom = rows[0], rows[-1]
    ramp = []
    for y in range(CELL):
        t = min(1.0, max(0.0, (y - top) / max(1, bottom - top)))
        for (t0, c0), (t1, c1) in zip(st["stops"], st["stops"][1:]):
            if t <= t1:
                ramp.append(mix(c0, c1, (t - t0) / (t1 - t0) if t1 > t0 else 0.0))
                break
    o, b = OUTLINE * K, int(BEVEL * K)
    img = []
    for y in range(CELL):
        line, m, dy = [], mask[y], dist[y]
        up = mask[y - b] if y >= b else None
        down = mask[y + b] if y + b < CELL else None
        for x in range(CELL):
            d = dy[x]
            if m[x]:
                c = ramp[y]
                if up is None or x < b or not up[x - b]:      # the edge faces up / left: lighter
                    c = mix(c, st["hi"], st["hi_mix"])
                elif down is None or x + b >= CELL or not down[x + b]:  # down / right: darker
                    c = mix(c, st["lo"], st["lo_mix"])
                line.append(c + (1.0,))
            elif d <= o:
                line.append(st["outline"] + (1.0,))
            elif st["rim"] is not None:
                r = RIM * K
                line.append(mix(st["rim"][0], st["rim"][1], (d - o) / r) + (1.0,) if d <= o + r else (0, 0, 0, 0.0))
            else:
                t = (d - o) / (GLOW * K)
                a = st["glow_alpha"] * (1.0 - t) ** 1.6 if t < 1.0 else 0.0
                line.append(st["glow"] + (a,))
        img.append(line)
    return img


def smaller(img, n):
    """`img` (rows of (r, g, b, a): rgb 0..255, a 0..1) made n x n by averaging, colours
    weighted by their alpha (no dark fringe round what is cut out). Returns rows of (r, g, b, a) floats, a 0..1."""
    size = len(img)
    f = size // n
    out = []
    for Y in range(n):
        line = []
        for X in range(n):
            r = g = bl = a = 0.0
            for y in range(Y * f, Y * f + f):
                row = img[y]
                for x in range(X * f, X * f + f):
                    pr, pg, pb, pa = row[x]
                    r += pr * pa
                    g += pg * pa
                    bl += pb * pa
                    a += pa
            line.append((r / a, g / a, bl / a, a / (f * f)) if a > 0 else (0.0, 0.0, 0.0, 0.0))
        out.append(line)
    return out


# ------------------------------------------------------------------------------------------------ PNG
def png_write(path, img):
    h, w = len(img), len(img[0])
    raw = bytearray()
    for line in img:
        raw.append(0)
        for r, g, b, a in line:
            raw += bytes((round(r), round(g), round(b), round(a * 255)))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def png_read(path):
    """An 8-bit RGBA or RGB PNG (not interlaced) as rows of (r, g, b, a) floats, a 0..1."""
    data = pathlib.Path(path).read_bytes()
    p, idat, w = 8, b"", 0
    while p < len(data):
        n, t = struct.unpack_from(">I4s", data, p)
        body = data[p + 8:p + 8 + n]
        if t == b"IHDR":
            w, h, depth, kind, _, _, lace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or kind not in (2, 6) or lace:
                raise SystemExit(f"{path}: must be an 8-bit RGBA or RGB PNG, not interlaced")
            bpp = 4 if kind == 6 else 3
        elif t == b"IDAT":
            idat += body
        p += 12 + n
    raw = zlib.decompress(idat)
    stride = w * bpp
    prev = bytearray(stride)
    out = []
    for y in range(h):
        f = raw[y * (stride + 1)]
        cur = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = cur[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                cur[i] = (cur[i] + a) & 255
            elif f == 2:
                cur[i] = (cur[i] + b) & 255
            elif f == 3:
                cur[i] = (cur[i] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                cur[i] = (cur[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        out.append([(cur[x * bpp], cur[x * bpp + 1], cur[x * bpp + 2], (cur[x * bpp + 3] if bpp == 4 else 255) / 255.0)
                    for x in range(w)])
        prev = cur
    return out


def to_size(img, n):
    """`img` (square) as n x n: averaged down when it is a multiple, else sampled at the nearest pixel first."""
    size = len(img)
    if size % n:
        m = n * max(1, size // n)
        img = [[img[y * size // m][x * size // m] for x in range(m)] for y in range(m)]
    return smaller(img, n)


def compose():
    tex = [[(0, 0, 0, 0.0)] * 128 for _ in range(128)]
    for i, ch in enumerate("sd"):
        m = png_read(MASTERS / f"rank_{ch}.png")
        if len(m) != len(m[0]):
            raise SystemExit(f"rank_{ch}.png: must be square (a cell of the grade strip)")
        for size, ox, oy in ((64, 64 * i, 0), (32, 32 * i, 96)):
            for y, line in enumerate(to_size(m, size)):
                tex[oy + y][ox:ox + size] = line
    png_write(TEXTURE, tex)
    print(f"{TEXTURE.relative_to(ROOT)}: 128 x 128")


def compose_hd():
    """(part menus12) ranks_hd.png: the masters of Z S A B C D at 256 x 256 in that order (Ps_Rank's PS_RANK_* order)."""
    tex = [[] for _ in range(MASTER)]
    for ch in "zsabcd":
        m = png_read(MASTERS / f"rank_{ch}.png")
        if len(m) != MASTER or len(m[0]) != MASTER:
            m = to_size(m, MASTER)
        for y in range(MASTER):
            tex[y].extend(m[y])
    png_write(TEXTURE_HD, tex)
    print(f"{TEXTURE_HD.relative_to(ROOT)}: {MASTER * 6} x {MASTER}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--compose", action="store_true", help="only the texture, from the masters")
    ap.add_argument("--hd", action="store_true", help="(part menus12) draw the Z, A, B, C masters too, then ranks_hd.png")
    ap.add_argument("--font", default=str(FONT))
    a = ap.parse_args()
    if a.hd:
        for ch in "ZABC":
            path = MASTERS / f"rank_{ch.lower()}.png"
            png_write(path, smaller(draw_letter(ch, a.font), MASTER))
            print(f"{path.relative_to(ROOT)}: {MASTER} x {MASTER}")
        compose_hd()
        return
    if not a.compose:
        for ch in "SD":
            path = MASTERS / f"rank_{ch.lower()}.png"
            png_write(path, smaller(draw_letter(ch, a.font), MASTER))
            print(f"{path.relative_to(ROOT)}: {MASTER} x {MASTER}")
    compose()


if __name__ == "__main__":
    sys.exit(main())
