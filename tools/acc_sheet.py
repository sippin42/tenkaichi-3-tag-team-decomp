#!/usr/bin/env python3
"""Accessories F3 (part 264): builds the review SHEET of the per-character fit from the 4-model viewer's batch pictures.

The pictures come from a window run of the game with
    BT3_VIEW4=1 BT3_MENU_MODE=60 BT3_VIEW4_TEST=all BT3_VIEW4_SHEET=1 BT3_VIEW4_ALLWAIT=25 BT3_VIEW4_TAUNT=0
    BT3_VIEW4_DIM=0 BT3_SHOT_DIR=<folder> BT3_TEST_ACC_FILE=<one test piece per part> (stdout to a file)
which shows the 161 characters four at a time and takes one picture of each set (log lines "bt3: view4: sheet picture:
characters a b c d", in the same order as the pictures).

Usage: python3 tools/acc_sheet.py <shot folder> <stdout file> <out folder> [--fit port/src/bt3_accessory_fit.h]
                                  [--names names.txt] [--heads]
Writes <out>/sheet_NN.png: one tile per character (its id, its name if given, and a red frame + "?" when the fit table
marks it as a guess). --heads: a closer crop (head and shoulders). Standard library only.
"""
import os
import re
import struct
import sys
import zlib

# Where each of the viewer's 4 slots stands in its default layout (fractions of the picture): 0 leader A (front left),
# 1 leader B (front right), 2 partner A (back left), 3 partner B (back right). Measured on the pictures of part 264.
SLOT_X = (0.322, 0.645, 0.195, 0.781)
BODY = (0.10, 0.78)    # top / bottom of a tile (fraction of the height): the whole body
HEADS = (0.26, 0.60)   # head and shoulders
HALF_W = 0.15          # half a tile's width (fraction of the width)

FONT = {
    "0": "01110 10001 10011 10101 11001 10001 01110", "1": "00100 01100 00100 00100 00100 00100 01110",
    "2": "01110 10001 00001 00010 00100 01000 11111", "3": "11110 00001 00001 01110 00001 00001 11110",
    "4": "00010 00110 01010 10010 11111 00010 00010", "5": "11111 10000 11110 00001 00001 10001 01110",
    "6": "00110 01000 10000 11110 10001 10001 01110", "7": "11111 00001 00010 00100 01000 01000 01000",
    "8": "01110 10001 10001 01110 10001 10001 01110", "9": "01110 10001 10001 01111 00001 00010 01100",
    "?": "01110 10001 00001 00010 00100 00000 00100", " ": "00000 00000 00000 00000 00000 00000 00000",
    "A": "01110 10001 10001 11111 10001 10001 10001", "B": "11110 10001 10001 11110 10001 10001 11110",
    "C": "01110 10001 10000 10000 10000 10001 01110", "D": "11110 10001 10001 10001 10001 10001 11110",
    "E": "11111 10000 10000 11110 10000 10000 11111", "F": "11111 10000 10000 11110 10000 10000 10000",
    "G": "01110 10001 10000 10111 10001 10001 01111", "H": "10001 10001 10001 11111 10001 10001 10001",
    "I": "01110 00100 00100 00100 00100 00100 01110", "J": "00111 00010 00010 00010 00010 10010 01100",
    "K": "10001 10010 10100 11000 10100 10010 10001", "L": "10000 10000 10000 10000 10000 10000 11111",
    "M": "10001 11011 10101 10101 10001 10001 10001", "N": "10001 10001 11001 10101 10011 10001 10001",
    "O": "01110 10001 10001 10001 10001 10001 01110", "P": "11110 10001 10001 11110 10000 10000 10000",
    "Q": "01110 10001 10001 10001 10101 10010 01101", "R": "11110 10001 10001 11110 10100 10010 10001",
    "S": "01111 10000 10000 01110 00001 00001 11110", "T": "11111 00100 00100 00100 00100 00100 00100",
    "U": "10001 10001 10001 10001 10001 10001 01110", "V": "10001 10001 10001 10001 10001 01010 00100",
    "W": "10001 10001 10001 10101 10101 10101 01010", "X": "10001 10001 01010 00100 01010 10001 10001",
    "Y": "10001 10001 01010 00100 00100 00100 00100", "Z": "11111 00001 00010 00100 01000 10000 11111",
    "(": "00010 00100 01000 01000 01000 00100 00010", ")": "01000 00100 00010 00010 00010 00100 01000",
    "%": "11001 11010 00010 00100 01000 01011 10011", "-": "00000 00000 00000 11111 00000 00000 00000",
    ".": "00000 00000 00000 00000 00000 01100 01100",
}


def read_ppm(path):
    d = open(path, "rb").read()
    tok, i = [], 0
    while len(tok) < 4:
        while d[i:i + 1].isspace():
            i += 1
        j = i
        while not d[j:j + 1].isspace():
            j += 1
        tok.append(d[i:j])
        i = j
    i += 1
    w, h = int(tok[1]), int(tok[2])
    return w, h, d[i:i + w * h * 3]


def write_png(path, w, h, rgb):
    raw = b"".join(b"\0" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    c = lambda t, x: struct.pack(">I", len(x)) + t + x + struct.pack(">I", zlib.crc32(t + x) & 0xFFFFFFFF)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + c(b"IDAT", zlib.compress(raw, 6)) + c(b"IEND", b""))


def tile_of(w, h, rgb, x0, y0, x1, y1, tw, th):
    """Crop (x0, y0)-(x1, y1) and scale it to tw x th (nearest pixel)."""
    out = bytearray(tw * th * 3)
    for ty in range(th):
        sy = min(h - 1, y0 + (y1 - y0) * ty // th)
        row = sy * w * 3
        for tx in range(tw):
            sx = min(w - 1, max(0, x0 + (x1 - x0) * tx // tw))
            o = (ty * tw + tx) * 3
            out[o:o + 3] = rgb[row + sx * 3:row + sx * 3 + 3]
    return out


def draw_text(img, iw, x, y, s, scale, col):
    for ch in s.upper():
        rows = FONT.get(ch, FONT[" "]).split()
        for r, row in enumerate(rows):
            for c, b in enumerate(row):
                if b == "1":
                    for dy in range(scale):
                        for dx in range(scale):
                            px, py = x + c * scale + dx, y + r * scale + dy
                            if 0 <= px < iw:
                                o = (py * iw + px) * 3
                                img[o:o + 3] = bytes(col)
        x += 6 * scale


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    shots, log, out = argv[:3]
    heads = "--heads" in argv
    names, flags = {}, set()
    if "--names" in argv:
        for line in open(argv[argv.index("--names") + 1], encoding="utf-8"):
            m = re.match(r"\s*(\d+)\s+(.*)", line)
            if m:
                names[int(m.group(1))] = m.group(2).strip()
    if "--fit" in argv:
        for line in open(argv[argv.index("--fit") + 1], encoding="utf-8"):
            m = re.search(r"/\* (\d+): ", line)
            if m:
                flags.add(int(m.group(1)))
    sets = [list(map(int, m.group(1).split())) for m in re.finditer(r"sheet picture: characters ([\d ]+)", open(log).read())]
    pics = sorted(f for f in os.listdir(shots) if f.endswith(".ppm"))
    if len(pics) != len(sets):
        print("warning: %d pictures for %d sets: matched in order" % (len(pics), len(sets)))
    top, bottom = HEADS if heads else BODY
    tw, th = (300, 250) if heads else (220, 400)
    cols, rows = (6, 4) if heads else (8, 2)
    tiles = []
    seen = set()
    for pic, chars in zip(pics, sets):
        w, h, rgb = read_ppm(os.path.join(shots, pic))
        for q, c in enumerate(chars):
            if c < 0 or c in seen:
                continue
            seen.add(c)
            x = int(SLOT_X[q] * w)
            t = tile_of(w, h, rgb, x - int(HALF_W * w), int(top * h), x + int(HALF_W * w), int(bottom * h), tw, th)
            tiles.append((c, t))
    tiles.sort()
    os.makedirs(out, exist_ok=True)
    per = cols * rows
    lab = 22
    for page in range((len(tiles) + per - 1) // per):
        W, H = cols * tw, rows * (th + lab)
        img = bytearray(b"\xff" * (W * H * 3))
        for k, (c, t) in enumerate(tiles[page * per:(page + 1) * per]):
            x0, y0 = (k % cols) * tw, (k // cols) * (th + lab)
            for yy in range(th):
                o = ((y0 + lab + yy) * W + x0) * 3
                img[o:o + tw * 3] = t[yy * tw * 3:(yy + 1) * tw * 3]
            bad = c in flags
            label = ("%d %s" % (c, names.get(c, ""))) [:tw // 12]
            draw_text(img, W, x0 + 4, y0 + 4, label + (" ?" if bad else ""), 2, (200, 0, 0) if bad else (0, 0, 0))
            col = (220, 0, 0) if bad else (160, 160, 160)
            for yy in range(y0, y0 + th + lab):
                for xx in (x0, x0 + 1, x0 + tw - 2, x0 + tw - 1) if not bad else range(x0, x0 + 3):
                    o = (yy * W + xx) * 3
                    img[o:o + 3] = bytes(col)
        name = os.path.join(out, "sheet_%02d.png" % (page + 1))
        write_png(name, W, H, img)
        print(name, "characters %d..%d" % (tiles[page * per][0], tiles[min(len(tiles), (page + 1) * per) - 1][0]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
