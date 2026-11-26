#!/usr/bin/env python3
"""Cosmetic accessories, part F2 (part 251): converts a modder's piece (glTF 2.0 + PNG + a short JSON) into the
game's own drawing format, a `.bt3acc` file the PC port loads as it is (port/src/bt3_accessory.c).

Usage:
    python3 tools/acc_convert.py piece.json [-o out.bt3acc]     convert (refuses a piece over the limits)
    python3 tools/acc_convert.py --check piece.json              only check: the limits, the piece's size and which
                                                                 part zone(s) it falls in; writes nothing
                                                                 (exit code 0 = accepted, 1 = not accepted)
    python3 tools/acc_convert.py --lang es [--check] piece.json  the same, said in Spanish in plain words
                                                                 (tools/acc_es.py; part 296)

Only the Python standard library is used (no Pillow, no numpy): any Python 3.8+ runs it.

The piece CONTRACT (what the modder must deliver) is written in
tagteam_pc_port/ACCESSORIES_BONES_RECON.md, section "Parte 251"; in short:
  - JSON: {"version": 1, "name": "...", "author": "...", "part": "head", "model": "x.glb", "texture": "x.png"}
    part = head | face | neck | back | wrist_left | wrist_right | waist
  - glTF 2.0 (.glb or .gltf) as Blender exports it with "+Y Up": metres, Y up, the character looks toward +Z,
    the character's left is +X. ORIGIN (0, 0, 0) = the part's anchor point (see ANCHORS below). One texture
    (TEXCOORD_0), triangles, no skin / animation.
  - PNG: square or not, each side a power of two from 8 to 256 (128 x 128 recommended), any colour type;
    converted to 256 colours. Transparency is ignored (pieces are opaque).
  - Limits: at most 600 strip vertices and 32 KB of drawing chain after conversion.

What the converter writes (`.bt3acc`, little-endian; see FORMAT below):
  - the VU1 program-0 chain already built (one DMA "ret" packet of batches: 5 header quadwords + up to 38 vertices
    each, then MSCNT), rigid (bone weight 1), texture coordinates and normals in the game's axes, game units;
  - the 8-bit texture (one index per pixel) and its 256-colour palette;
  - the part, the material slot the port uses for the black outline (14 of the owner's row), the shading ramp;
  - a version and an FNV-1a 64 hash of everything after the header, checked by the loader.
The conversion is deterministic: the same inputs give the same bytes (same hash).
"""
import base64
import hashlib
import json
import math
import os
import struct
import sys
import zlib

FORMAT_VERSION = 1
MAGIC = b"BT3ACC\0\0"
HEADER_SIZE = 128

# ---------------------------------------------------------------------------------------------- the contract
# Part name -> (part number in the file, anchor node of the game's skeleton). The node numbers are the game's
# (ACCESSORIES_BONES_RECON.md 1.3): the same in all 161 characters.
PARTS = {
    "head": (0, 0x2F),
    "face": (1, 0x2F),
    "neck": (2, 0x2E),
    "back": (3, 0x11),
    "wrist_left": (4, 0x23),
    "wrist_right": (5, 0x15),
    "waist": (6, 0x03),
}

# Anchor points on the reference body, Goku (Early) (character id 0) in its rest T pose, measured in the game's
# model data (node origin, ACCESSORIES_BONES_RECON.md part 251) and written here in the modder's glTF space:
# metres, feet on the ground at Y = 0, Y up, the character looks toward +Z, its left is +X.
# (game -> glTF: X = x / 10, Y = -y / 10, Z = -z / 10)
ANCHORS = {
    "head": (0.0, 1.625, 0.014),
    "face": (0.0, 1.625, 0.014),
    "neck": (0.0, 1.528, -0.013),
    "back": (0.0, 1.314, 0.044),
    "wrist_left": (0.737, 1.454, -0.026),
    "wrist_right": (-0.737, 1.454, -0.026),
    "waist": (0.0, 1.009, 0.061),
}

# (part 252) Each part's ZONE: the box a piece of that part should stay inside, in metres around the part's anchor
# point (the modder's axes: +Y up, +Z front, +X the character's left). It is where the part "starts and ends" on the
# reference body, drawn as a coloured volume in the modder template (tools/modder_template); its size is the maximum
# size of a piece of that part. Outside it the converter warns (it does not refuse: F3 decides the final rules).
ZONES = {
    "head": ((-0.25, -0.05, -0.25), (0.25, 0.55, 0.25)),         # on / around the head, up to 0.25 m above the hair
    "face": ((-0.20, -0.12, 0.00), (0.20, 0.20, 0.30)),          # in front of the face: glasses, masks
    "neck": ((-0.16, -0.12, -0.16), (0.16, 0.10, 0.20)),         # collars, scarves
    "back": ((-0.30, -0.45, -0.60), (0.30, 0.40, -0.10)),        # behind the chest: capes, swords, backpacks
    "wrist_left": ((-0.15, -0.10, -0.10), (0.05, 0.10, 0.10)),   # bracelets, watches: forearm end (toward -X = elbow)
    "wrist_right": ((-0.05, -0.10, -0.10), (0.15, 0.10, 0.10)),  # the same, mirrored (elbow toward +X)
    "waist": ((-0.30, -0.20, -0.25), (0.30, 0.30, 0.25)),        # belts, sashes, things on the hips (the sash: +0.12..+0.19)
}

UNITS_PER_METRE = 10.0      # 1 glTF metre = 10 game units (Goku (Early): head joint 16.25 units = 1.625 m)
MAX_STRIP_VERTICES = 600
MAX_CHAIN_BYTES = 32 * 1024
MAX_BATCH = 38              # program 0: 6 + 6n quadwords of output must fit in 238 (prog0_prog1.md)
TEX_MIN, TEX_MAX, TEX_RECOMMENDED = 8, 256, 128
MATERIAL_SLOT = 14          # outline id = slot + owner's alpha row x 15 (BtlObjMdl_InitAlphaSlots)
RAMP_INDEX = 0              # shading ramp palette number (CBP 0x3D00 + 4 x n): 0 is used by all 161 models (part 251 scan)

# Fixed GS places (written again by the loader, which owns them): the characters' texture block, where every
# object uploads its own textures before drawing (ObjDraw_UploadTextures), and the first CLUT blocks.
TBP = 0x3480
CBP = 0x3C00
RAMP_TBP = 0x3D40
RAMP_CBP = 0x3D00


class PieceError(Exception):
    """A piece that cannot be read. `code` / `info`: the same problem as data, for translations (part 296)."""
    def __init__(self, msg, code="", info=None):
        Exception.__init__(self, msg)
        self.code = code
        self.info = info or {}


class Msg(str):
    """(part 296) A warning or error text that also carries a `code` and its numbers (`info`), so that another layer
    (acc_es.py, the modders' COMPROBAR tool) can say it in other words. It is a str: the English output is unchanged."""
    def __new__(cls, text, code="", **info):
        m = str.__new__(cls, text)
        m.code = code
        m.info = info
        return m


def fail(msg, code="", **info):
    raise PieceError(msg, code, info)


# --------------------------------------------------------------------------------------------------- PNG
def read_png(path):
    """Returns (width, height, list of (r, g, b) per pixel, has_transparency). Standard library only."""
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        fail("%s: not a PNG file" % path, "png_bad")
    pos = 8
    ihdr = None
    plte = None
    trns = None
    idat = []
    while pos + 8 <= len(data):
        length, ctype = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", chunk)
        elif ctype == b"PLTE":
            plte = chunk
        elif ctype == b"tRNS":
            trns = chunk
        elif ctype == b"IDAT":
            idat.append(chunk)
        elif ctype == b"IEND":
            break
    if ihdr is None:
        fail("%s: PNG without a header" % path, "png_bad")
    w, h, depth, ctype, comp, filt, interlace = ihdr
    if interlace != 0:
        fail("%s: interlaced PNG; save it again without interlacing" % path, "png_interlaced")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if channels is None:
        fail("%s: unknown PNG colour type %d" % (path, ctype), "png_bad")
    if depth not in (1, 2, 4, 8, 16) or (depth < 8 and ctype not in (0, 3)):
        fail("%s: PNG bit depth %d not supported for colour type %d" % (path, depth, ctype), "png_bad")
    raw = zlib.decompress(b"".join(idat))
    bpp = max(1, channels * depth // 8)
    stride = (w * channels * depth + 7) // 8
    rows = []
    prev = bytearray(stride)
    p = 0
    for _ in range(h):
        ftype = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        if ftype == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif ftype == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif ftype == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif ftype == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        elif ftype != 0:
            fail("%s: bad PNG filter %d" % (path, ftype), "png_bad")
        rows.append(line)
        prev = line

    def samples(line):
        if depth == 8:
            return list(line)
        if depth == 16:
            return [line[i] for i in range(0, len(line), 2)]  # high byte
        out = []
        mask = (1 << depth) - 1
        for byte in line:
            for shift in range(8 - depth, -1, -depth):
                out.append((byte >> shift) & mask)
        return out

    pixels = []
    transparent = False
    for line in rows:
        s = samples(line)
        for x in range(w):
            if ctype == 3:
                idx = s[x]
                if plte is None or idx * 3 + 2 >= len(plte):
                    fail("%s: palette index out of range" % path, "png_bad")
                pixels.append((plte[idx * 3], plte[idx * 3 + 1], plte[idx * 3 + 2]))
                if trns is not None and idx < len(trns) and trns[idx] < 255:
                    transparent = True
            elif ctype == 0:
                v = s[x]
                if depth < 8:
                    v = v * 255 // ((1 << depth) - 1)
                pixels.append((v, v, v))
            elif ctype == 4:
                v = s[2 * x]
                pixels.append((v, v, v))
                transparent |= s[2 * x + 1] < 255
            elif ctype == 2:
                pixels.append(tuple(s[3 * x:3 * x + 3]))
            else:
                pixels.append(tuple(s[4 * x:4 * x + 3]))
                transparent |= s[4 * x + 3] < 255
    return w, h, pixels, transparent


def quantise(pixels):
    """256-colour palette + one index per pixel. Exact when the picture has 256 colours or fewer, else median cut.
    Deterministic (sorted, no random)."""
    counts = {}
    for c in pixels:
        counts[c] = counts.get(c, 0) + 1
    if len(counts) <= 256:
        palette = sorted(counts, key=lambda c: (-counts[c], c))
    else:
        def stats(box):  # (weight, channel): the widest channel x the pixels in the box
            total = sum(n for _, n in box)
            best = (0, 0)
            if len(box) >= 2:
                for ch in range(3):
                    span = max(c[ch] for c, _ in box) - min(c[ch] for c, _ in box)
                    if span * total > best[0]:
                        best = (span * total, ch)
            return best

        boxes = [sorted(counts.items())]
        box_stats = [stats(boxes[0])]
        while len(boxes) < 256:
            bi = max(range(len(boxes)), key=lambda i: (box_stats[i][0], -i))
            if box_stats[bi][0] == 0:
                break
            ch = box_stats[bi][1]
            box = sorted(boxes[bi], key=lambda cn: (cn[0][ch], cn[0]))
            total = sum(n for _, n in box)
            acc = 0
            cut = 1
            for i, (_, n) in enumerate(box):
                acc += n
                if acc * 2 >= total:
                    cut = max(1, min(len(box) - 1, i + 1))
                    break
            boxes[bi:bi + 1] = [box[:cut], box[cut:]]
            box_stats[bi:bi + 1] = [stats(box[:cut]), stats(box[cut:])]
        palette = []
        for box in boxes:
            total = sum(n for _, n in box)
            palette.append(tuple(int(round(sum(c[k] * n for c, n in box) / total)) for k in range(3)))
        palette = sorted(set(palette))
    index_of = {}
    for c in counts:
        best, bd = 0, None
        for i, p in enumerate(palette):
            d = (c[0] - p[0]) ** 2 + (c[1] - p[1]) ** 2 + (c[2] - p[2]) ** 2
            if bd is None or d < bd:
                best, bd = i, d
                if d == 0:
                    break
        index_of[c] = best
    palette = list(palette) + [(0, 0, 0)] * (256 - len(palette))
    return palette, bytes(index_of[c] for c in pixels), len(counts)


# -------------------------------------------------------------------------------------------------- glTF
COMPONENT = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
TYPE_SIZE = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def load_gltf(path):
    data = open(path, "rb").read()
    bin_chunk = None
    if data[:4] == b"glTF":
        version, length = struct.unpack_from("<II", data, 4)
        if version != 2:
            fail("%s: glTF version %d; only glTF 2.0 is supported" % (path, version), "gltf_bad")
        pos = 12
        doc = None
        while pos + 8 <= length:
            clen, ctype = struct.unpack_from("<II", data, pos)
            chunk = data[pos + 8:pos + 8 + clen]
            if ctype == 0x4E4F534A:
                doc = json.loads(chunk.decode("utf-8"))
            elif ctype == 0x004E4942:
                bin_chunk = chunk
            pos += 8 + clen
        if doc is None:
            fail("%s: GLB without its JSON chunk" % path, "gltf_bad")
    else:
        try:
            doc = json.loads(data.decode("utf-8"))
        except ValueError:
            fail("%s: neither a .glb nor a .gltf (JSON) file" % path, "gltf_bad")
    if not str(doc.get("asset", {}).get("version", "")).startswith("2"):
        fail("%s: not a glTF 2.0 file" % path, "gltf_bad")
    for ext in doc.get("extensionsRequired", []):
        fail("%s: needs the glTF extension %s (compression); export again without compression (Draco off, no "
             "quantization)" % (path, ext), "gltf_compressed", ext=ext)
    base = os.path.dirname(os.path.abspath(path))
    buffers = []
    for i, b in enumerate(doc.get("buffers", [])):
        uri = b.get("uri")
        if uri is None:
            if bin_chunk is None:
                fail("%s: buffer %d has no data" % (path, i), "gltf_bad")
            buffers.append(bin_chunk)
        elif uri.startswith("data:"):
            buffers.append(base64.b64decode(uri.split(",", 1)[1]))
        else:
            p = os.path.join(base, uri.replace("%20", " "))
            if not os.path.isfile(p):
                fail("%s: its buffer file %s is missing (keep the .bin next to the .gltf, or export .glb)" % (path, uri),
                     "gltf_bin_missing", uri=uri)
            buffers.append(open(p, "rb").read())
    return doc, buffers


def read_accessor(doc, buffers, index):
    acc = doc["accessors"][index]
    if "sparse" in acc:
        fail("sparse glTF accessors are not supported; export again from Blender with default settings", "gltf_sparse")
    fmt, size = COMPONENT[acc["componentType"]]
    n = TYPE_SIZE[acc["type"]]
    count = acc["count"]
    if "bufferView" not in acc:
        return [(0,) * n] * count
    view = doc["bufferViews"][acc["bufferView"]]
    buf = buffers[view["buffer"]]
    start = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    stride = view.get("byteStride", 0) or size * n
    out = []
    for i in range(count):
        out.append(struct.unpack_from("<%d%s" % (n, fmt), buf, start + i * stride))
    if acc.get("normalized"):
        scale = {5121: 255.0, 5123: 65535.0, 5120: 127.0, 5122: 32767.0}[acc["componentType"]]
        out = [tuple(max(-1.0, v / scale) for v in t) for t in out]
    return out


def mat_mul(a, b):  # column-major 4x4 (glTF), result = a * b
    return [sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4)) for c in range(4) for r in range(4)]


def node_matrix(node):
    if "matrix" in node:
        return list(node["matrix"])
    t = node.get("translation", [0, 0, 0])
    q = node.get("rotation", [0, 0, 0, 1])
    s = node.get("scale", [1, 1, 1])
    x, y, z, w = q
    r = [1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
         2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
         2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)]
    return [r[0] * s[0], r[1] * s[0], r[2] * s[0], 0,
            r[3] * s[1], r[4] * s[1], r[5] * s[1], 0,
            r[6] * s[2], r[7] * s[2], r[8] * s[2], 0,
            t[0], t[1], t[2], 1]


def gltf_triangles(path):
    """Every triangle of the default scene in world space: list of 3 vertices (position, normal or None, uv)."""
    doc, buffers = load_gltf(path)
    warnings = []
    if doc.get("skins"):
        warnings.append(Msg("the glTF has a skin (armature): ignored, the piece is rigid", "skin"))
    if doc.get("animations"):
        warnings.append(Msg("the glTF has animations: ignored", "animations"))
    scenes = doc.get("scenes", [])
    roots = scenes[doc.get("scene", 0)]["nodes"] if scenes else list(range(len(doc.get("nodes", []))))
    tris = []
    materials = set()
    stack = [(n, [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]) for n in roots]
    while stack:
        ni, parent = stack.pop(0)
        node = doc["nodes"][ni]
        m = mat_mul(parent, node_matrix(node))
        for child in node.get("children", []):
            stack.append((child, m))
        if "mesh" not in node:
            continue
        # normal matrix: inverse transpose of the 3x3 part
        a = [[m[c * 4 + r] for c in range(3)] for r in range(3)]
        det = (a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0])
               + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]))
        if abs(det) < 1e-12:
            fail("%s: a node has a zero scale" % path, "zero_scale", node=node.get("name", ""))
        inv_t = [[(a[(r + 1) % 3][(c + 1) % 3] * a[(r + 2) % 3][(c + 2) % 3]
                   - a[(r + 1) % 3][(c + 2) % 3] * a[(r + 2) % 3][(c + 1) % 3]) / det for c in range(3)] for r in range(3)]
        for prim in doc["meshes"][node["mesh"]]["primitives"]:
            mode = prim.get("mode", 4)
            if mode not in (4, 5, 6):
                warnings.append(Msg("a primitive of mode %d (points / lines) was skipped" % mode, "prim_mode", mode=mode))
                continue
            attrs = prim["attributes"]
            if "POSITION" not in attrs:
                continue
            if "TEXCOORD_0" not in attrs:
                fail("%s: a mesh has no UV map (TEXCOORD_0); unwrap it in Blender before exporting" % path, "no_uv",
                     node=node.get("name", ""), nodes=[n.get("name", "") for n in doc.get("nodes", [])])
            materials.add(prim.get("material", -1))
            pos = read_accessor(doc, buffers, attrs["POSITION"])
            nrm = read_accessor(doc, buffers, attrs["NORMAL"]) if "NORMAL" in attrs else None
            uv = read_accessor(doc, buffers, attrs["TEXCOORD_0"])
            idx = [i[0] for i in read_accessor(doc, buffers, prim["indices"])] if "indices" in prim else list(range(len(pos)))
            if mode == 4:
                faces = [idx[i:i + 3] for i in range(0, len(idx) - 2, 3)]
            elif mode == 5:
                faces = [idx[i:i + 3] for i in range(len(idx) - 2)]
            else:
                faces = [[idx[0], idx[i], idx[i + 1]] for i in range(1, len(idx) - 1)]

            def vert(i):
                p = pos[i]
                wp = tuple(m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r] for r in range(3))
                wn = None
                if nrm is not None:
                    n = nrm[i]
                    wn = tuple(inv_t[r][0] * n[0] + inv_t[r][1] * n[1] + inv_t[r][2] * n[2] for r in range(3))
                return wp, wn, (uv[i][0], uv[i][1])

            for f in faces:
                tris.append([vert(i) for i in f])
    if len(materials) > 1:
        warnings.append(Msg("the glTF has %d materials: all of them use the one PNG texture of the JSON" % len(materials),
                            "materials", n=len(materials)))
    return tris, warnings


# ---------------------------------------------------------------------------------------------- geometry
def normalise(v):
    l = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    return (0.0, -1.0, 0.0) if l < 1e-12 else (v[0] / l, v[1] / l, v[2] / l)


def to_game(tris):
    """glTF metres (Y up, looks +Z, left +X) -> game units in the anchor's own axes (up -y, looks -z, left +x):
    a rotation of 180 degrees about X (no mirroring) and x10. Missing normals: smooth normals by position."""
    out = []
    missing = any(v[1] is None for t in tris for v in t)
    smooth = {}
    if missing:
        for t in tris:
            a, b, c = (v[0] for v in t)
            u = (b[0] - a[0], b[1] - a[1], b[2] - a[2])
            w = (c[0] - a[0], c[1] - a[1], c[2] - a[2])
            n = (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])
            for v in t:
                key = tuple(round(x, 6) for x in v[0])
                s = smooth.get(key, (0.0, 0.0, 0.0))
                smooth[key] = (s[0] + n[0], s[1] + n[1], s[2] + n[2])
    for t in tris:
        tri = []
        for p, n, uv in t:
            if n is None:
                n = smooth[tuple(round(x, 6) for x in p)]
            n = normalise(n)
            gp = (p[0] * UNITS_PER_METRE, -p[1] * UNITS_PER_METRE, -p[2] * UNITS_PER_METRE)
            gn = (n[0], -n[1], -n[2])
            tri.append((gp, gn, (uv[0], uv[1])))
        out.append(tri)
    return out


def weld(tris):
    """Unique vertices (same position, normal and UV) and triangles as index triples; degenerate ones dropped."""
    verts = []
    index = {}
    faces = []
    for t in tris:
        f = []
        for p, n, uv in t:
            key = (tuple(round(x, 5) for x in p), tuple(round(x, 4) for x in n), tuple(round(x, 5) for x in uv))
            if key not in index:
                index[key] = len(verts)
                verts.append((p, n, uv))
            f.append(index[key])
        if len(set(f)) == 3:
            faces.append(tuple(f))
    return verts, faces


def stripify(faces):
    """Greedy triangle strips over shared edges. The GS draws both sides of a triangle (program 0 has no culling),
    so the order of the vertices in a strip does not matter, only adjacency."""
    edge_tris = {}
    for ti, f in enumerate(faces):
        for k in range(3):
            e = tuple(sorted((f[k], f[(k + 1) % 3])))
            edge_tris.setdefault(e, []).append(ti)
    used = [False] * len(faces)

    def grow(a, b, taken):
        strip = []
        while True:
            nxt = None
            for ti in edge_tris.get(tuple(sorted((a, b))), []):
                if not used[ti] and ti not in taken:
                    nxt = ti
                    break
            if nxt is None:
                return strip
            c = [v for v in faces[nxt] if v != a and v != b][0]
            taken.add(nxt)
            strip.append(c)
            a, b = b, c

    strips = []
    for ti, f in enumerate(faces):
        if used[ti]:
            continue
        best = None
        for r in range(3):
            a, b, c = f[r], f[(r + 1) % 3], f[(r + 2) % 3]
            taken = {ti}
            tail = grow(b, c, taken)
            if best is None or len(tail) > len(best[1]):
                best = ([a, b, c], tail, taken)
        strip = best[0] + best[1]
        for t in best[2]:
            used[t] = True
        strips.append(strip)
    return strips


def batches_of(strips):
    """Packs the strips into program-0 batches of at most 38 vertices. Strips in one batch are joined by repeating
    the last vertex of one and the first of the next (zero-area triangles, not drawn); a strip longer than a batch
    goes on in the next one starting again from its last two vertices."""
    out = []
    cur = []
    for s in strips:
        while s:
            room = MAX_BATCH - len(cur) - (2 if cur else 0)
            if len(s) <= room:
                if cur:
                    cur += [cur[-1], s[0]]
                cur += s
                s = []
            elif not cur:
                cur = s[:MAX_BATCH]
                s = s[MAX_BATCH - 2:]
                out.append(cur)
                cur = []
            elif room >= 3 and len(s) > MAX_BATCH:
                cur += [cur[-1], s[0]] + s[:room]
                s = s[room - 2:]
                out.append(cur)
                cur = []
            else:
                out.append(cur)
                cur = []
    if cur:
        out.append(cur)
    return out


# ------------------------------------------------------------------------------------------- the formats
def log2(n):
    return n.bit_length() - 1


def tex0_words(tw, th, tbw):
    """TEX0_1 of the texture layer and TEX0_2 of the shading ramp, as 4 words (lo, hi, lo, hi)."""
    t1 = (TBP | tbw << 14 | 0x13 << 20 | tw << 26 | th << 30 | 1 << 34 | 0 << 35 | CBP << 37 | 1 << 61)
    t2_lo = 0x21310000 | RAMP_TBP                       # TBW 4, PSMT8, 256 x 256 (the game's ramp TEX0)
    t2_hi = 0x2000000E | (RAMP_CBP + 4 * RAMP_INDEX) << 5   # TCC 1, TFX 1 (decal), CLD 1; ramp palettes 4 blocks apart
    return [t1 & 0xFFFFFFFF, t1 >> 32, t2_lo, t2_hi]


def build_chain(verts, batches, tw, th, tbw):
    f2w = lambda x: struct.unpack("<I", struct.pack("<f", x))[0]
    t = tex0_words(tw, th, tbw)
    stream = []
    for b in batches:
        n = len(b)
        stream.append(0x6C058000)  # UNPACK V4-32, 5 quadwords at TOP + 0
        tag1 = n | 1 << 46 | 0x5C << 47 | 3 << 60
        tag2 = n | 1 << 15 | 1 << 46 | 0x25C << 47 | 3 << 60
        stream += [0x00000001, 0x10000000, 0x0E, 0,       # GIF tag: 1 loop of A+D
                   t[0], t[1], 0x06, 0,                   # TEX0_1
                   t[2], t[3], 0x07, 0,                   # TEX0_2
                   tag1 & 0xFFFFFFFF, tag1 >> 32, 0x412, 0,
                   tag2 & 0xFFFFFFFF, tag2 >> 32, 0x412, 0]
        stream.append(0x6C008005 | (3 * n) << 16)       # UNPACK V4-32, 3n quadwords at TOP + 5
        for vi in b:
            p, nr, uv = verts[vi]
            stream += [f2w(p[0]), f2w(p[1]), f2w(p[2]), f2w(1.0),
                       f2w(nr[0]), f2w(nr[1]), f2w(nr[2]), 0,
                       f2w(uv[0]), f2w(uv[1]), f2w(1.0), 0]
        stream.append(0x17000000)  # MSCNT
    while (2 + len(stream)) % 4:
        stream.append(0)           # VIF NOP
    qwc = (2 + len(stream)) // 4 - 1
    words = [0x60000000 | qwc, 0] + stream + [0x70000000, 0, 0, 0]  # DMA ret ... end marker
    return struct.pack("<%dI" % len(words), *words)


def fnv1a64(data):
    h = 0xCBF29CE484222325
    for b in data:
        h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def zone_report(part, lo_m, hi_m):
    """Where the piece (box lo_m..hi_m, metres around the anchor of `part`) sits on the reference body: how much of it
    is inside each part's zone, and by how much it sticks out of its own part's zone (side by side)."""
    ax = ANCHORS[part]
    blo = [lo_m[k] + ax[k] for k in range(3)]
    bhi = [hi_m[k] + ax[k] for k in range(3)]
    inside = []
    for name, (zmin, zmax) in ZONES.items():
        a = ANCHORS[name]
        frac = 1.0
        for k in range(3):
            zl, zh = zmin[k] + a[k], zmax[k] + a[k]
            ext = bhi[k] - blo[k]
            if ext < 1e-6:
                frac *= 1.0 if zl - 1e-6 <= blo[k] <= zh + 1e-6 else 0.0
            else:
                frac *= max(0.0, min(bhi[k], zh) - max(blo[k], zl)) / ext
        if frac > 0.0:
            inside.append((round(frac * 100), name))
    inside.sort(key=lambda t: (-t[0], t[1]))
    zmin, zmax = ZONES[part]
    outside = []
    axis = ("X (+ = the character's left)", "Y (+ = up)", "Z (+ = front)")
    for k in range(3):
        if lo_m[k] < zmin[k] - 1e-6:
            outside.append("%.3f m beyond -%s" % (zmin[k] - lo_m[k], axis[k][0]))
        if hi_m[k] > zmax[k] + 1e-6:
            outside.append("%.3f m beyond +%s" % (hi_m[k] - zmax[k], axis[k][0]))
    return {"inside": inside, "outside": outside}


def print_check(json_path, part, tris, strip_vertices, batches, chain_bytes, w, h, colours, lo_m, hi_m, zones, warnings, errors):
    zmin, zmax = ZONES[part]
    ok = lambda b: "OK" if b else "OVER THE LIMIT"
    tex_ok = all(not (s & (s - 1)) and TEX_MIN <= s <= TEX_MAX for s in (w, h))
    print("CHECK %s" % json_path)
    print("  part: %s (anchor node 0x%02X; origin of the glTF = that anchor point)" % (part, PARTS[part][1]))
    print("  limits:")
    print("    strip vertices  %4d / %d   %s   (%d triangles in %d batches)" % (strip_vertices, MAX_STRIP_VERTICES,
                                                                              ok(strip_vertices <= MAX_STRIP_VERTICES), tris, batches))
    print("    drawing chain  %5d / %d bytes   %s" % (chain_bytes, MAX_CHAIN_BYTES, ok(chain_bytes <= MAX_CHAIN_BYTES)))
    print("    texture        %d x %d (each side a power of two, %d..%d; %d x %d recommended)   %s   %d colours (-> 256)"
          % (w, h, TEX_MIN, TEX_MAX, TEX_RECOMMENDED, TEX_RECOMMENDED, "OK" if tex_ok else "NOT ALLOWED", colours))
    print("  size: %.3f x %.3f x %.3f m (X x Y x Z); the %s zone allows %.2f x %.2f x %.2f m"
          % (hi_m[0] - lo_m[0], hi_m[1] - lo_m[1], hi_m[2] - lo_m[2], part, zmax[0] - zmin[0], zmax[1] - zmin[1], zmax[2] - zmin[2]))
    print("  box around the anchor (m): X %.3f..%.3f  Y %.3f..%.3f  Z %.3f..%.3f" % (lo_m[0], hi_m[0], lo_m[1], hi_m[1], lo_m[2], hi_m[2]))
    print("  %s zone (m):              X %.3f..%.3f  Y %.3f..%.3f  Z %.3f..%.3f" % (part, zmin[0], zmax[0], zmin[1], zmax[1], zmin[2], zmax[2]))
    if zones["outside"]:
        print("  zone: OUTSIDE the %s zone: %s" % (part, "; ".join(zones["outside"])))
    else:
        print("  zone: inside the %s zone" % part)
    if zones["inside"]:
        print("  falls in: %s" % ", ".join("%s %d %%" % (n, f) for f, n in zones["inside"]))
    else:
        print("  falls in: no zone at all (is the origin at the anchor point? are the axes +Y up / +Z front?)")
    for wmsg in warnings:
        print("  WARNING: " + wmsg)
    for e in errors:
        print("  ERROR: " + e)
    print("RESULT: %s" % ("NOT ACCEPTED (fix the errors above)" if errors else
                          ("ACCEPTED, with warnings" if warnings else "ACCEPTED")))


def convert(json_path, out_path=None, quiet=False, check=False):
    base = os.path.dirname(os.path.abspath(json_path))
    try:
        meta = json.load(open(json_path, "r", encoding="utf-8"))
    except ValueError as e:
        fail("%s: not valid JSON (%s)" % (json_path, e))
    if not isinstance(meta, dict):
        fail("%s: the JSON must be an object { ... }" % json_path)
    if meta.get("version", 1) != 1:
        fail("%s: \"version\" must be 1" % json_path)
    part = meta.get("part")
    if part not in PARTS:
        fail("%s: \"part\" must be one of %s (got %r)" % (json_path, ", ".join(PARTS), part))
    stem = os.path.splitext(os.path.basename(json_path))[0]
    model = meta.get("model") or next((stem + e for e in (".glb", ".gltf") if os.path.isfile(os.path.join(base, stem + e))), stem + ".glb")
    texture = meta.get("texture") or stem + ".png"
    model_path = os.path.join(base, model)
    tex_path = os.path.join(base, texture)
    for p, what in ((model_path, "model"), (tex_path, "texture")):
        if not os.path.isfile(p):
            fail("%s: the %s file %s does not exist" % (json_path, what, p))
    name = str(meta.get("name", stem))
    author = str(meta.get("author", ""))

    tris, warnings = gltf_triangles(model_path)
    if not tris:
        fail("%s: no triangles in the default scene" % model_path, "no_triangles")
    gtris = to_game(tris)
    verts, faces = weld(gtris)
    if not faces:
        fail("%s: every triangle has zero area" % model_path, "zero_area")
    batches = batches_of(stripify(faces))
    strip_vertices = sum(len(b) for b in batches)
    uv_out = sum(1 for v in verts if not (-0.001 <= v[2][0] <= 1.001 and -0.001 <= v[2][1] <= 1.001))
    if uv_out:
        warnings.append(Msg("%d vertices have UVs outside 0..1 (the texture repeats there)" % uv_out, "uv_outside", n=uv_out))

    errors = []
    w, h, pixels, transparent = read_png(tex_path)
    for side, what in ((w, "width"), (h, "height")):
        if side & (side - 1) or not TEX_MIN <= side <= TEX_MAX:
            msg = Msg("%s: texture %s %d: each side must be a power of two from %d to %d (128 x 128 recommended)"
                      % (tex_path, what, side, TEX_MIN, TEX_MAX), "tex_side", w=w, h=h)
            if not check:
                fail(msg, msg.code, **msg.info)
            errors.append(msg)
    if w > TEX_RECOMMENDED or h > TEX_RECOMMENDED:
        warnings.append(Msg("texture %d x %d: above the recommended 128 x 128 (allowed up to 256 x 256)" % (w, h), "tex_big", w=w, h=h))
    if transparent:
        warnings.append(Msg("the PNG has transparent pixels: transparency is ignored, the piece is drawn opaque", "transparent"))
    palette, indices, colours = quantise(pixels)
    if colours > 256:
        warnings.append(Msg("texture reduced from %d colours to 256" % colours, "colours", n=colours))
    tw, th = log2(w), log2(h)
    tbw = max(2, (w + 127) // 128 * 2)

    chain = build_chain(verts, batches, tw, th, tbw)
    if strip_vertices > MAX_STRIP_VERTICES:
        errors.append(Msg("%d strip vertices after conversion: the limit is %d (fewer polygons, or fewer UV seams / "
                          "hard edges: every split vertex counts)" % (strip_vertices, MAX_STRIP_VERTICES), "strip_vertices",
                          n=strip_vertices, limit=MAX_STRIP_VERTICES, triangles=len(faces)))
    if len(chain) > MAX_CHAIN_BYTES:
        errors.append(Msg("drawing chain of %d bytes: the limit is %d" % (len(chain), MAX_CHAIN_BYTES), "chain_bytes",
                          n=len(chain), limit=MAX_CHAIN_BYTES, triangles=len(faces)))

    # (part 252) the piece's box in the modder's metres around the anchor, and the zones it falls in
    xs = [v[0] for v in verts]
    lo = [min(p[k] for p in xs) for k in range(3)]
    hi = [max(p[k] for p in xs) for k in range(3)]
    lo_m = (lo[0] / UNITS_PER_METRE, -hi[1] / UNITS_PER_METRE, -hi[2] / UNITS_PER_METRE)
    hi_m = (hi[0] / UNITS_PER_METRE, -lo[1] / UNITS_PER_METRE, -lo[2] / UNITS_PER_METRE)
    zones = zone_report(part, lo_m, hi_m)
    if zones["outside"]:
        warnings.append(Msg("the piece sticks out of the %s zone: %s (see the template)" % (part, ", ".join(zones["outside"])),
                            "zone_outside", part=part, lo_m=lo_m, hi_m=hi_m))
    if check:
        print_check(json_path, part, len(faces), strip_vertices, len(batches), len(chain), w, h, min(colours, 256),
                    lo_m, hi_m, zones, warnings, errors)
        return {"errors": errors, "warnings": warnings, "zones": zones,
                # (part 296) the numbers of the check, for other layers (acc_es.py)
                "facts": {"part": part, "triangles": len(faces), "strip_vertices": strip_vertices, "batches": len(batches),
                          "chain_bytes": len(chain), "w": w, "h": h, "colours": min(colours, 256),
                          "lo_m": lo_m, "hi_m": hi_m, "model": model_path, "texture": tex_path}}
    if errors:
        fail("%s: out of limits:\n  - %s" % (json_path, "\n  - ".join(errors)))

    pal_bytes = b"".join(struct.pack("<4B", r, g, b, 0x80) for r, g, b in palette)
    name_b = name.encode("utf-8")[:31].ljust(32, b"\0")
    author_b = author.encode("utf-8")[:15].ljust(16, b"\0")
    part_no, node = PARTS[part]
    chain_ofs = HEADER_SIZE
    pix_ofs = chain_ofs + len(chain)
    pal_ofs = pix_ofs + len(indices)
    size = pal_ofs + len(pal_bytes)
    payload = chain + indices + pal_bytes
    header = bytearray(HEADER_SIZE)
    struct.pack_into("<8sIIII", header, 0, MAGIC, FORMAT_VERSION, size, part_no, node)
    struct.pack_into("<IIIIII", header, 24, chain_ofs, len(chain), pix_ofs, len(indices), pal_ofs, len(pal_bytes))
    struct.pack_into("<HHHHBBBB", header, 48, w, h, strip_vertices, len(faces), MATERIAL_SLOT, RAMP_INDEX, len(batches), 0)
    struct.pack_into("<Q", header, 64, fnv1a64(payload))
    header[80:112] = name_b
    header[112:128] = author_b
    out = bytes(header) + payload
    if out_path is None:
        out_path = os.path.join(base, stem + ".bt3acc")
    open(out_path, "wb").write(out)

    report = {
        "out": out_path, "name": name, "part": part, "anchor_node": "0x%02X" % node,
        "triangles": len(faces), "unique_vertices": len(verts), "strip_vertices": strip_vertices,
        "batches": len(batches), "chain_bytes": len(chain), "texture": "%dx%d" % (w, h), "colours": min(colours, 256),
        "bytes": len(out), "fnv64": "%016x" % fnv1a64(payload), "sha256": hashlib.sha256(out).hexdigest(),
        "box_game_units": [[round(x, 3) for x in lo], [round(x, 3) for x in hi]],
        "warnings": warnings,
    }
    if not quiet:
        print("%s -> %s" % (json_path, out_path))
        print("  part %s (anchor node 0x%02X), %d triangles, %d strip vertices (limit %d) in %d batches, chain %d bytes "
              "(limit %d)" % (part, node, len(faces), strip_vertices, MAX_STRIP_VERTICES, len(batches), len(chain), MAX_CHAIN_BYTES))
        print("  texture %d x %d, %d colours -> 8 bits / 256-colour palette" % (w, h, min(colours, 256)))
        print("  box in game units (anchor = 0; up = -y, front = -z): x %.2f..%.2f  y %.2f..%.2f  z %.2f..%.2f"
              % (lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]))
        print("  file %d bytes, hash fnv64 %s, sha256 %s" % (len(out), report["fnv64"], report["sha256"]))
        for wmsg in warnings:
            print("  WARNING: " + wmsg)
    return report


def main(argv):
    args = list(argv)
    out = None
    check = "--check" in args
    if check:
        args.remove("--check")
    lang = "en"
    if "--lang" in args:      # (part 296) --lang es: the result said in Spanish, in plain words (acc_es.py)
        i = args.index("--lang")
        lang = args[i + 1] if i + 1 < len(args) else ""
        del args[i:i + 2]
        if lang not in ("en", "es"):
            print("--lang: en or es")
            return 2
    if "-o" in args:
        i = args.index("-o")
        out = args[i + 1]
        del args[i:i + 2]
    if len(args) != 1:
        print(__doc__.split("\n\n")[1])
        return 2
    if lang == "es":
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import acc_es
        return acc_es.main_es(args[0], out, check)
    try:
        r = convert(args[0], out, check=check)
    except PieceError as e:
        print("ERROR: %s" % e)
        if check:
            print("RESULT: NOT ACCEPTED (fix the error above)")
        return 1
    return 1 if check and r["errors"] else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
