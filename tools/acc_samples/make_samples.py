#!/usr/bin/env python3
"""Writes the three test pieces of part 251 (cube, ring, simple hat) as a modder would deliver them: a .glb
(glTF 2.0, Blender's "+Y Up" axes, metres, origin = the head's anchor point), a PNG and the short JSON.
Everything is made here from numbers: no asset of the game is used.

Usage: python3 tools/acc_samples/make_samples.py [out_dir]     (default: this script's folder)
Then:  python3 tools/acc_convert.py <out_dir>/cube.json   (and ring.json, hat.json)
"""
import json
import math
import os
import struct
import sys
import zlib

# 5 x 7 glyphs for the letters the cube's faces carry (rows top to bottom, 1 = ink).
FONT = {
    "F": ["11111", "10000", "10000", "11110", "10000", "10000", "10000"],
    "B": ["11110", "10001", "10001", "11110", "10001", "10001", "11110"],
    "L": ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "T": ["11111", "00100", "00100", "00100", "00100", "00100", "00100"],
    "U": ["10001", "10001", "10001", "10001", "10001", "10001", "01110"],
}


def write_png(path, w, h, rgb):
    raw = b"".join(b"\0" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def write_glb(path, name, positions, normals, uvs, indices, image_uri):
    def pack(fmt, items):
        return b"".join(struct.pack(fmt, *it) for it in items)

    blobs = [pack("<3f", positions), pack("<3f", normals), pack("<2f", uvs), struct.pack("<%dH" % len(indices), *indices)]
    views, offset, binary = [], 0, b""
    for i, b in enumerate(blobs):
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(b), "target": 34963 if i == 3 else 34962})
        pad = (4 - len(b) % 4) % 4
        binary += b + b"\0" * pad
        offset += len(b) + pad
    lo = [min(p[k] for p in positions) for k in range(3)]
    hi = [max(p[k] for p in positions) for k in range(3)]
    doc = {
        "asset": {"version": "2.0", "generator": "BT3 Tag Team acc_samples (part 251)"},
        "scene": 0, "scenes": [{"nodes": [0]}],
        "nodes": [{"name": name, "mesh": 0}],
        "meshes": [{"name": name, "primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                                                  "indices": 3, "material": 0}]}],
        "materials": [{"name": name, "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.0}}],
        "textures": [{"source": 0}], "images": [{"uri": image_uri}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(positions), "type": "VEC3", "min": lo, "max": hi},
            {"bufferView": 1, "componentType": 5126, "count": len(normals), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": len(uvs), "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": len(indices), "type": "SCALAR"},
        ],
        "bufferViews": views, "buffers": [{"byteLength": len(binary)}],
    }
    js = json.dumps(doc, separators=(",", ":"), sort_keys=True).encode()
    js += b" " * ((4 - len(js) % 4) % 4)
    total = 12 + 8 + len(js) + 8 + len(binary)
    open(path, "wb").write(struct.pack("<4sII", b"glTF", 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js
                           + struct.pack("<II", len(binary), 0x004E4942) + binary)


def write_json(path, name, part, stem):
    meta = {"version": 1, "name": name, "author": "Tag Team part 251 (test piece)", "part": part,
            "model": stem + ".glb", "texture": stem + ".png"}
    open(path, "w", newline="\n").write(json.dumps(meta, indent=2) + "\n")


# ------------------------------------------------------------------------------------------------- cube
def make_cube(out):
    """A 12 cm cube floating 42 cm above the head's anchor point. Each face has its own colour and letter, written
    so it reads correctly from outside: F = front (+Z, where the character looks), B = back, L = the character's
    left (+X), R = its right (-X), T = top, U = under. A mirrored or turned piece shows at once."""
    s, cy = 0.06, 0.42
    faces = [  # letter, colour, outward normal, (right, up) axes as seen from outside
        ("F", (220, 40, 40), (0, 0, 1), (1, 0, 0), (0, 1, 0)),
        ("B", (40, 90, 220), (0, 0, -1), (-1, 0, 0), (0, 1, 0)),
        ("L", (40, 180, 60), (1, 0, 0), (0, 0, -1), (0, 1, 0)),
        ("R", (230, 200, 40), (-1, 0, 0), (0, 0, 1), (0, 1, 0)),
        ("T", (240, 240, 240), (0, 1, 0), (1, 0, 0), (0, 0, -1)),
        ("U", (150, 60, 190), (0, -1, 0), (1, 0, 0), (0, 0, 1)),
    ]
    W = H = 128
    rgb = bytearray(W * H * 3)
    pos, nrm, uv, idx = [], [], [], []
    for fi, (letter, col, n, r, u) in enumerate(faces):
        cx0, cy0 = (fi % 4) * 32, (fi // 4) * 32
        for y in range(32):
            for x in range(32):
                gx, gy = (x - 6) // 4, (y - 2) // 4
                ink = 0 <= gx < 5 and 0 <= gy < 7 and FONT[letter][gy][gx] == "1"
                border = x in (0, 31) or y in (0, 31)
                c = (20, 20, 20) if ink or border else col
                o = ((cy0 + y) * W + cx0 + x) * 3
                rgb[o:o + 3] = bytes(c)
        base = len(pos)
        for (a, b) in ((-1, 1), (1, 1), (1, -1), (-1, -1)):  # corners: top-left, top-right, bottom-right, bottom-left
            p = [s * (n[k] + a * r[k] + b * u[k]) for k in range(3)]
            p[1] += cy
            pos.append(tuple(p))
            nrm.append(tuple(float(x) for x in n))
            uv.append(((cx0 + (0.5 + 0.5 * a) * 32) / W, (cy0 + (0.5 - 0.5 * b) * 32) / H))
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    write_png(os.path.join(out, "cube.png"), W, H, rgb)
    write_glb(os.path.join(out, "cube.glb"), "cube", pos, nrm, uv, idx, "cube.png")
    write_json(os.path.join(out, "cube.json"), "Test cube", "head", "cube")


# ------------------------------------------------------------------------------------------------- ring
def make_ring(out):
    """A flat ring (torus) floating over the head: radius 12 cm, tube 2 cm, 36 cm above the anchor point.
    Texture: 8 coloured stripes around it, the one at the front (+Z) red."""
    R, r, cy, seg, sides = 0.12, 0.02, 0.36, 24, 8
    W = H = 64
    rgb = bytearray(W * H * 3)
    for y in range(H):
        for x in range(W):
            k = x * 8 // W
            c = (210, 40, 40) if k == 0 else ((235, 190, 50) if k % 2 else (250, 230, 120))
            if y % 16 == 0:
                c = (120, 80, 20)
            rgb[(y * W + x) * 3:(y * W + x) * 3 + 3] = bytes(c)
    pos, nrm, uv, idx = [], [], [], []
    for i in range(seg + 1):
        a = 2 * math.pi * i / seg  # a = 0 at the front (+Z), going toward +X (the character's left)
        ca, sa = math.cos(a), math.sin(a)
        for j in range(sides + 1):
            b = 2 * math.pi * j / sides
            cb, sb = math.cos(b), math.sin(b)
            d = R + r * cb
            pos.append((d * sa, cy + r * sb, d * ca))
            nrm.append((cb * sa, sb, cb * ca))
            uv.append((i / seg, j / sides))  # the seam (i = seg) keeps its own vertices with u = 1
    for i in range(seg):
        for j in range(sides):
            a0 = i * (sides + 1) + j
            a1 = a0 + sides + 1
            idx += [a0, a1, a0 + 1, a0 + 1, a1, a1 + 1]
    write_png(os.path.join(out, "ring.png"), W, H, rgb)
    write_glb(os.path.join(out, "ring.glb"), "ring", pos, nrm, uv, idx, "ring.png")
    write_json(os.path.join(out, "ring.json"), "Test ring", "head", "ring")


# -------------------------------------------------------------------------------------------------- hat
def make_hat(out):
    """A simple top hat: brim (radius 20 cm) 20 cm above the head's anchor point, crown 11 cm wide and 13 cm tall,
    flat top. Texture: dark crown, a red band, a white star on the front (+Z) of the band, grey brim."""
    seg = 20
    y0, rb, rc, hc, band = 0.20, 0.20, 0.11, 0.13, 0.03
    W = H = 64
    rgb = bytearray(W * H * 3)
    for y in range(H):
        for x in range(W):
            if y < 32:      # crown side: u = around (0 = front), v = height; band at the bottom
                c = (200, 30, 40) if y >= 24 else (40, 40, 55)
                if y >= 24 and (x < 4 or x >= 60) and 25 <= y <= 30:
                    c = (250, 250, 250)  # the star / mark at the front (u = 0)
            elif y < 48:    # brim
                c = (110, 110, 120)
            else:           # top
                c = (55, 55, 75)
            rgb[(y * W + x) * 3:(y * W + x) * 3 + 3] = bytes(c)
    pos, nrm, uv, idx = [], [], [], []

    def ring(radius, y, n, vrow, ufix=None):
        start = len(pos)
        for i in range(seg + 1):
            a = 2 * math.pi * i / seg
            pos.append((radius * math.sin(a), y, radius * math.cos(a)))
            nn = n(a)
            nrm.append(nn)
            uv.append((i / seg if ufix is None else ufix(a), vrow))
        return start

    side = lambda a: (math.sin(a), 0.0, math.cos(a))
    up = lambda a: (0.0, 1.0, 0.0)
    down = lambda a: (0.0, -1.0, 0.0)

    def quads(r0, r1):
        for i in range(seg):
            idx.extend([r0 + i, r1 + i, r0 + i + 1, r0 + i + 1, r1 + i, r1 + i + 1])

    # crown side (v 0.02 top .. 0.48 bottom, band at the bottom quarter)
    top_side = ring(rc, y0 + hc, side, 0.02)
    band_top = ring(rc, y0 + band, side, 0.37)
    band_top2 = ring(rc, y0 + band, side, 0.38)
    bottom_side = ring(rc, y0, side, 0.48)
    quads(top_side, band_top)
    quads(band_top2, bottom_side)
    # brim, top and bottom faces (v in the grey rows)
    brim_in_up = ring(rc, y0, up, 0.55)
    brim_out_up = ring(rb, y0, up, 0.70)
    quads(brim_in_up, brim_out_up)
    brim_in_dn = ring(rc, y0 - 0.004, down, 0.55)
    brim_out_dn = ring(rb, y0 - 0.004, down, 0.70)
    quads(brim_out_dn, brim_in_dn)
    brim_edge_a = ring(rb, y0, side, 0.72)
    brim_edge_b = ring(rb, y0 - 0.004, side, 0.74)
    quads(brim_edge_a, brim_edge_b)
    # flat top: a fan from the centre
    centre = len(pos)
    pos.append((0.0, y0 + hc, 0.0))
    nrm.append((0.0, 1.0, 0.0))
    uv.append((0.5, 0.875))
    rim = ring(rc, y0 + hc, up, 0.80)
    for i in range(seg + 1):
        a = 2 * math.pi * i / seg
        uv[rim + i] = (0.5 + 0.4 * math.sin(a), 0.875 + 0.1 * math.cos(a))
    for i in range(seg):
        idx.extend([centre, rim + i, rim + i + 1])
    write_png(os.path.join(out, "hat.png"), W, H, rgb)
    write_glb(os.path.join(out, "hat.glb"), "hat", pos, nrm, uv, idx, "hat.png")
    write_json(os.path.join(out, "hat.json"), "Test hat", "head", "hat")


# ------------------------------------------------------------------------------------- the other parts (part 264)
def torus(axis, centre, rx, rz, r, seg, sides):
    """A torus around `axis` ("y": lying flat, "x": around the forearm), radii rx / rz (an ellipse), tube r. UV: u around,
    v around the tube."""
    pos, nrm, uv, idx = [], [], [], []
    for i in range(seg + 1):
        a = 2 * math.pi * i / seg
        for j in range(sides + 1):
            b = 2 * math.pi * j / sides
            ca, sa, cb, sb = math.cos(a), math.sin(a), math.cos(b), math.sin(b)
            if axis == "y":   # a = 0 at the front (+Z)
                p = (centre[0] + (rx + r * cb) * sa, centre[1] + r * sb, centre[2] + (rz + r * cb) * ca)
                n = (cb * sa, sb, cb * ca)
            else:             # around X: a = 0 on top (+Y)
                p = (centre[0] + r * sb, centre[1] + (rx + r * cb) * ca, centre[2] + (rz + r * cb) * sa)
                n = (sb, cb * ca, cb * sa)
            pos.append(p)
            nrm.append(n)
            uv.append((i / seg, j / sides))
    for i in range(seg):
        for j in range(sides):
            a0 = i * (sides + 1) + j
            a1 = a0 + sides + 1
            idx += [a0, a1, a0 + 1, a0 + 1, a1, a1 + 1]
    return pos, nrm, uv, idx


def stripes(path, base, mark):
    """64 x 64: the piece's colour, a darker line, and the first eighth (u 0..1/8 = the front or the top) in `mark`."""
    W = H = 64
    rgb = bytearray()
    for y in range(H):
        for x in range(W):
            c = mark if x < 8 else base
            if y % 16 < 3:
                c = tuple(v // 2 for v in c)
            rgb += bytes(c)
    write_png(path, W, H, rgb)


def make_parts(out):
    """Test pieces for the parts other than the head (part 264, the fit sheet): a collar (neck), a round shield on the
    back (back), a bracelet on each wrist, a belt (waist; part 268: over the reference body's sash, 0.116..0.192 m ABOVE
    the waist anchor, 0.172 m half-width, 0.13 m half-depth). Each one's first eighth is white: the front (or the top)."""
    pieces = [
        ("collar", "Test collar", "neck", torus("y", (0.0, -0.03, 0.0), 0.085, 0.085, 0.015, 24, 8), (60, 160, 70)),
        ("bracelet_l", "Test bracelet L", "wrist_left", torus("x", (-0.06, 0.0, 0.0), 0.075, 0.075, 0.012, 20, 6), (200, 60, 200)),
        ("bracelet_r", "Test bracelet R", "wrist_right", torus("x", (0.06, 0.0, 0.0), 0.075, 0.075, 0.012, 20, 6), (40, 190, 210)),
        ("belt", "Test belt", "waist", torus("y", (0.0, 0.154, 0.005), 0.19, 0.145, 0.022, 28, 6), (150, 90, 40)),
        ("shield", "Test back shield", "back", torus("y", (0.0, 0.05, -0.25), 0.10, 0.10, 0.05, 20, 8), (70, 90, 220)),
    ]
    for stem, name, part, (pos, nrm, uv, idx), col in pieces:
        stripes(os.path.join(out, stem + ".png"), col, (250, 250, 250))
        write_glb(os.path.join(out, stem + ".glb"), stem, pos, nrm, uv, idx, stem + ".png")
        write_json(os.path.join(out, stem + ".json"), name, part, stem)


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
    os.makedirs(out, exist_ok=True)
    make_cube(out)
    make_ring(out)
    make_hat(out)
    make_parts(out)
    print("written: cube, ring, hat, collar, bracelet_l, bracelet_r, belt, shield (.glb .png .json) in %s" % out)
