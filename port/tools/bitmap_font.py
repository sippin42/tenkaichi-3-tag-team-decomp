#!/usr/bin/env python3
"""The Tag Team bitmap font: the owner's letter sheets (port/assets/tagteamfont/src) into the atlas the game reads.

The sources are six square RGBA sheets (1254 x 1254 today; any size works, as long as the six have the same size and
the same 8 x 6 grid: every distance below is a fraction of the sheet's size) drawn in the style of the game's menu labels, a grid of 8 x 6 cells:
upper / lower / symbols, each in the selected colour (orange, "active") and the unselected one (lavender,
"inactive"). The game alternates between the two when an entry is selected, so both must have the same shape:

  1. each cell's letter is found from the alpha (the union of the two colours' letters, after lining the inactive
     one up with the active one: the sheets were drawn separately and can be a few pixels apart);
  2. one alpha for both (the larger of the two), so the letters do not change shape between the two states;
  3. despill: every pixel that is not fully opaque takes the colour of the nearest opaque pixels of its own sheet
     (the sheets were cut from a magenta background and their soft edges kept some of it), and fully transparent
     pixels are black;
  4. the baseline of each row: the median bottom of the row's letters that sit on it (no descender, not raised);
     rows with too few of those use the sheet's usual distance from the cell's top;
  5. the letters are packed in one atlas per colour, same places in both, and their metrics written to
     tagteam.bmf (text, read by port/src/gs/menu_text.c).

Usage: python3 port/tools/bitmap_font.py [--src port/assets/tagteamfont/src] [--out port/third_party/fonts/tagteam]
Needs Pillow only.
"""
import argparse
import os
import sys

from PIL import Image, ImageChops, ImageFilter, ImageMath

GRID = 8, 6
SHEETS = [  # name, rows of characters (one string per row of the grid; ' ' = an empty cell)
    ("upper", ["ABCDEFGH", "IJKLMNOP", "QRSTUVWX", "YZ012345", "6789.,:!", "?-+/()&'"]),
    ("lower", ["abcdefgh", "ijklmnop", "qrstuvwx", "yz      ", "        ", "        "]),
    ("symbols", ["áéíóúÁÉÍ", "ÓÚñÑüÜ¿¡", ";%#\"*_=<", ">[]@$~^|", "àèìòùâêî", "ôûçÇäöãõ"]),
]
# letters that stand on the baseline (no descender, not raised): the row's baseline is their median bottom
ON_BASELINE = set("ABCDEFGHIKLMNOPRSTUVWXYZ0123456789abcdefhiklmnorstuvwxzáéíóúÁÉÍÓÚñÑüÜàèìòùâêîôûäöãõ%#!?&")
ALPHA_MIN = 24  # alpha that counts as part of a letter when measuring


REF = 1254.0  # the size the constants below were measured at; they scale with the sheet (SCALE)
SCALE = 1.0


def spx(n):
    """n pixels of a 1254-pixel sheet, in this sheet's pixels."""
    return max(1, int(round(n * SCALE)))


def load(path):
    im = Image.open(path).convert("RGBA")
    if im.size[0] != im.size[1]:
        sys.exit(f"{path}: {im.size[0]} x {im.size[1]}, expected a square sheet")
    return im


def runs(profile):
    """[start, end) of the runs of non-zero values."""
    out, start = [], None
    for i, v in enumerate(profile + [0]):
        if v and start is None:
            start = i
        elif not v and start is not None:
            out.append([start, i])
            start = None
    return out


def merge_to(segs, n):
    """Joins the closest neighbours until there are n segments (a letter in two pieces: '"', accents, ...)."""
    while len(segs) > n:
        gaps = [segs[i + 1][0] - segs[i][1] for i in range(len(segs) - 1)]
        k = gaps.index(min(gaps))
        segs[k:k + 2] = [[segs[k][0], segs[k + 1][1]]]
    return segs


def cells_of(act, ina):
    """The 8 x 6 letter boxes of a sheet pair, from the alpha of both (the sheets are not a regular grid)."""
    alpha = ImageChops.lighter(alpha_mask(act), alpha_mask(ina))
    w, h = alpha.size
    px = alpha.load()
    rowp = [1 if any(px[x, y] for x in range(0, w, 2)) else 0 for y in range(h)]
    bands = merge_to(runs(rowp), GRID[1])
    if len(bands) != GRID[1]:
        sys.exit(f"found {len(bands)} rows of letters, expected {GRID[1]}")
    boxes = []
    for y0, y1 in bands:
        colp = [1 if any(px[x, y] for y in range(y0, y1)) else 0 for x in range(w)]
        cols = merge_to(runs(colp), GRID[0])
        if len(cols) != GRID[0]:
            sys.exit(f"found {len(cols)} letters in a row, expected {GRID[0]}")
        pad = spx(12)
        boxes.append([(max(0, x0 - pad), max(0, y0 - pad), min(w, x1 + pad), min(h, y1 + pad)) for x0, x1 in cols])
    return boxes


def alpha_mask(im):
    return im.getchannel("A").point(lambda a: 255 if a >= ALPHA_MIN else 0)


def best_shift(a, b, reach=None):
    """The (dx, dy) that moves letter b onto letter a (two L images of one cell), by the least mean difference."""
    reach = reach if reach is not None else spx(8)
    best = (0, 0, None)
    small_a = a.resize((a.width // 2, a.height // 2))
    small_b = b.resize((b.width // 2, b.height // 2))
    for dy in range(-reach // 2, reach // 2 + 1):
        for dx in range(-reach // 2, reach // 2 + 1):
            moved = ImageChops.offset(small_b, dx, dy)
            diff = sum(ImageChops.difference(small_a, moved).histogram()[i] * i for i in range(256))
            if best[2] is None or diff < best[2]:
                best = (dx, dy, diff)
    dx2, dy2 = best[0] * 2, best[1] * 2
    best = (dx2, dy2, None)
    for dy in range(dy2 - 1, dy2 + 2):
        for dx in range(dx2 - 1, dx2 + 2):
            moved = ImageChops.offset(b, dx, dy)
            diff = sum(ImageChops.difference(a, moved).histogram()[i] * i for i in range(256))
            if best[2] is None or diff < best[2]:
                best = (dx, dy, diff)
    return best[0], best[1]


def bleed(im, rounds=None):
    """Colour of every not-fully-opaque pixel from the opaque ones around it (repeated growth); alpha kept."""
    rounds = rounds if rounds is not None else spx(10)
    r, g, b, a = im.split()
    known = a.point(lambda v: 255 if v == 255 else 0)
    chans = [ImageChops.multiply(c, known) for c in (r, g, b)]
    for _ in range(rounds):
        k_blur = known.filter(ImageFilter.BoxBlur(1))
        grown = [c.filter(ImageFilter.BoxBlur(1)) for c in chans]
        new = []
        for c, gc in zip(chans, grown):
            ev = getattr(ImageMath, "unsafe_eval", None) or ImageMath.eval
            est = ev("convert(float(g) * 255.0 / (float(k) + 0.001), 'L')", g=gc, k=k_blur)
            new.append(Image.composite(c, est, known))
        newly = k_blur.point(lambda v: 255 if v > 0 else 0)
        chans = [ImageChops.multiply(c, newly) for c in new]
        known = newly
    out = Image.merge("RGBA", (*chans, a))
    zero = a.point(lambda v: 255 if v == 0 else 0)
    black = Image.new("RGBA", im.size, (0, 0, 0, 0))
    return Image.composite(black, out, zero)


def split_layers(atlas):
    """One colour's atlas into its two layers (owner's request 2026-11-09, DECISIONS_PENDING N5): the "silhouette"
    (the whole letter, in its edge colour: outline, shadow, the dark inside of A / B / O) and the "fill" (only the
    gradient, its alpha = how much of the pixel is fill colour). The game draws every letter's silhouette first, then
    every fill, so letters that overlap merge into one outline and no edge cuts another letter's fill.

    Per pixel p (straight alpha a): the edge colour E is the sheet's dark colour (median of the dark opaque pixels);
    m = the brightest channel; fill weight w = (m - m(E)) / (m(fill) - m(E)) clamped to 0..1, where m(fill) is the
    low end of the fill's brightness (5th percentile of the bright cluster, split from the dark one at the middle
    of the two medians). Fill colour F = (p - (1 - w) E) / w; the silhouette keeps p where w = 0 (the edge's own
    shading) and E under the fill. Drawn as silhouette, then fill at alpha w * a: the original pixel again."""
    W, H = atlas.size
    px = atlas.load()
    opaque = [px[x, y] for y in range(0, H, 2) for x in range(0, W, 2) if px[x, y][3] >= 250]
    ms = sorted(max(p[:3]) for p in opaque)
    lo, hi = ms[len(ms) // 10], ms[len(ms) * 9 // 10]
    mid = (lo + hi) / 2
    dark = [p for p in opaque if max(p[:3]) < mid]
    bright = sorted(max(p[:3]) for p in opaque if max(p[:3]) >= mid)
    E = tuple(sorted(c[k] for c in dark)[len(dark) // 2] for k in range(3))
    mE = max(E)
    mF = bright[len(bright) // 20]
    sil = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    fil = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ps, pf = sil.load(), fil.load()
    for y in range(H):
        for x in range(W):
            r, g, b, a = px[x, y]
            if a == 0:
                continue
            w = (max(r, g, b) - mE) / max(1.0, mF - mE)
            w = 0.0 if w < 0.0 else 1.0 if w > 1.0 else w
            if w <= 0.0:
                ps[x, y] = (r, g, b, a)
                continue
            f = [int(round(min(255.0, max(0.0, (c - (1.0 - w) * e) / w)))) for c, e in zip((r, g, b), E)]
            ps[x, y] = (E[0], E[1], E[2], a)
            pf[x, y] = (f[0], f[1], f[2], int(round(w * a)))
    return sil, fil, E, mF


def main():
    ap = argparse.ArgumentParser()
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap.add_argument("--src", default=os.path.join(root, "port", "assets", "tagteamfont", "src"))
    ap.add_argument("--out", default=os.path.join(root, "port", "third_party", "fonts", "tagteam"))
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)

    global SCALE
    glyphs = []  # (char, active RGBA crop, inactive RGBA crop, baseline in the crop)
    size = None
    differ = total = 0  # (edge pixels whose alpha differed between the two colours, before the common alpha)
    for name, rows in SHEETS:
        act = load(os.path.join(args.src, f"{name}_active.png"))
        ina = load(os.path.join(args.src, f"{name}_inactive.png"))
        if size is None:
            size = act.size[0]
            SCALE = size / REF
        if act.size != (size, size) or ina.size != (size, size):
            sys.exit(f"{name}: the six sheets must have the same size ({size} x {size})")
        bottoms_all = []
        per_row = []
        grid = cells_of(act, ina)
        for ry, row in enumerate(rows):
            cells = []
            bottoms = []
            for cx, ch in enumerate(row):
                if ch == " ":
                    continue
                box = grid[ry][cx]
                ca, ci = act.crop(box), ina.crop(box)
                ma, mi = alpha_mask(ca), alpha_mask(ci)
                dx, dy = best_shift(ma, mi)
                ci = ImageChops.offset(ci, dx, dy)
                # (offset wraps around: clear what came in from the far edges)
                if dx or dy:
                    clear = Image.new("L", ci.size, 255)
                    w, h = ci.size
                    if dx > 0: clear.paste(0, (0, 0, dx, h))
                    if dx < 0: clear.paste(0, (w + dx, 0, w, h))
                    if dy > 0: clear.paste(0, (0, 0, w, dy))
                    if dy < 0: clear.paste(0, (0, h + dy, w, h))
                    ci.putalpha(ImageChops.multiply(ci.getchannel("A"), clear))
                alpha = ImageChops.lighter(ca.getchannel("A"), ci.getchannel("A"))
                d = ImageChops.difference(alpha_mask(ca), alpha_mask(ci)).histogram()[255]
                differ += d
                total += alpha.point(lambda v: 255 if v >= ALPHA_MIN else 0).histogram()[255]
                bb = alpha.point(lambda v: 255 if v >= ALPHA_MIN else 0).getbbox()
                if bb is None:
                    print(f"{name}: cell {cx},{ry} ({ch!r}) is empty", file=sys.stderr)
                    continue
                ca.putalpha(alpha)
                ci.putalpha(alpha)
                cells.append((ch, bleed(ca), bleed(ci), bb, box))
                if ch in ON_BASELINE:
                    bottoms.append(bb[3])
            per_row.append((cells, bottoms))
            if len(bottoms) >= 2:
                bottoms_all.append(sorted(bottoms)[len(bottoms) // 2])
        usual = sorted(bottoms_all)[len(bottoms_all) // 2]
        for cells, bottoms in per_row:
            base = sorted(bottoms)[len(bottoms) // 2] if len(bottoms) >= 2 else usual
            for ch, ca, ci, bb, box in cells:
                glyphs.append((ch, ca.crop(bb), ci.crop(bb), base - bb[1], name))

    # cap height: the median height above the baseline of the capitals that stand on it
    print(f"letter pixels whose shape differed between orange and lavender (after lining up): {differ} of {total} "
          f"({100.0 * differ / max(1, total):.1f}%): both now use the same alpha")
    caps = sorted(g[3] for g in glyphs if g[0] in "BDEFHIKLMNPRTUVWXZ")
    cap = caps[len(caps) // 2]
    xs = sorted(g[3] for g in glyphs if g[0] in "xzvwunmr")
    xheight = xs[len(xs) // 2]
    # pack: rows of glyphs into 2048-wide atlases (both colours at the same places)
    W, pad = 2048, 2
    x = y = rowh = 0
    places = []
    for ch, a, i, top, sheet in glyphs:
        if x + a.width + pad > W:
            x, y, rowh = 0, y + rowh + pad, 0
        places.append((x, y))
        x += a.width + pad
        rowh = max(rowh, a.height)
    H = y + rowh
    atlas_a = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    atlas_i = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    lines = [
        "# Tag Team bitmap font: made by port/tools/bitmap_font.py from port/assets/tagteamfont/src. Do not edit.",
        f"bmf 1 tagteam_active.png tagteam_inactive.png {W} {H} cap {cap} xheight {xheight}",
        "# code x y w h top: the atlas box in atlas pixels; top = the box's top edge above the baseline.",
        "# The reader uses every size only as a fraction of cap (the capitals' height), so sheets of another",
        "# resolution (same 8 x 6 grid) need no change in code.",
    ]
    for (ch, a, i, top, sheet), (px, py) in zip(glyphs, places):
        atlas_a.paste(a, (px, py))
        atlas_i.paste(i, (px, py))
        lines.append(f"{ord(ch)} {px} {py} {a.width} {a.height} {top}")
    atlas_a.save(os.path.join(args.out, "tagteam_active.png"), optimize=True)
    atlas_i.save(os.path.join(args.out, "tagteam_inactive.png"), optimize=True)
    # the two layers of each colour (split_layers): silhouettes first, fills over them
    names = []
    for atlas, state in ((atlas_a, "active"), (atlas_i, "inactive")):
        sil, fil, edge, bright = split_layers(atlas)
        sil.save(os.path.join(args.out, f"tagteam_{state}_edge.png"), optimize=True)
        fil.save(os.path.join(args.out, f"tagteam_{state}_fill.png"), optimize=True)
        names += [f"tagteam_{state}_edge.png", f"tagteam_{state}_fill.png"]
        print(f"{state}: edge colour {edge}, fill from brightness {bright}")
    lines.insert(2, "layers " + " ".join(names))
    # calibration against the disc's labels (overlaid captures of the main menu, 2026-11-10): capitals 1.25 x the
    # label's cap height, letters 0.06 cap closer (their outlines overlap, as the disc's), baseline 0.11 cap lower
    lines.insert(4, "fit 1250 -60 110")
    lines.insert(2, "# layers: active edge, active fill, inactive edge, inactive fill: every edge of a string, then every fill")
    with open(os.path.join(args.out, "tagteam.bmf"), "w", encoding="ascii", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"{len(glyphs)} glyphs, cap {cap} px, x-height {xheight} px, atlas {W} x {H} -> {args.out}")


if __name__ == "__main__":
    main()
