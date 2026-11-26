#!/usr/bin/env python3
"""Builds the accessories template for modders (part 252): glTF 2.0 files that open in Blender (File > Import >
glTF 2.0) with a generic mannequin, each part's ZONE as a named, coloured, semi-transparent volume, the anchor point and
axes of each part, a ruler and the limits written in the scene.

HARD RULE: nothing here comes from a model or asset of the game. The mannequin is made of plain shapes (ellipsoids,
cylinders, boxes) placed on joint positions that are NUMBERS (the reference skeleton of ACCESSORIES_BONES_RECON.md,
parts 211 / 251: Goku (Early)'s rest pose, measured as coordinates only); the zones, anchors and limits are the ones of
tools/acc_convert.py (imported from there: one source of truth).

Usage: python3 tools/modder_template/make_template.py [out_dir]   (default: this script's folder)
(part 296b) It also writes template_<part>_es.glb: the same 7 templates with every text in Spanish.
Writes: mannequin_reference.glb (the whole body, feet on the ground, every zone),
        template_<part>.glb for the 7 parts (the same body moved so THAT part's anchor point is the origin),
        sample_<part>.json (one per part).
"""
import json
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import acc_convert as ac  # noqa: E402  (tools/acc_convert.py: PARTS, ANCHORS, ZONES, limits)

PART_TITLE = {"head": "HEAD", "face": "FACE", "neck": "NECK", "back": "BACK", "wrist_left": "WRIST LEFT",
              "wrist_right": "WRIST RIGHT", "waist": "WAIST"}

# (part 296b) The language of every text of a template: the objects' and materials' names, the flat letters, the custom
# properties. "en" = the templates as they were (byte for byte); "es" = the same scene with all of it in Spanish
# (decimal comma, as in GUIDE_ES), written as template_<part>_es.glb.
LANG = "en"
PART_ES = {"head": "cabeza", "face": "cara", "neck": "cuello", "back": "espalda", "wrist_left": "muñeca izquierda",
           "wrist_right": "muñeca derecha", "waist": "cintura"}


def tr(en, es):
    return es if LANG == "es" else en


def pname(part):
    """The part's name inside a text: its key in English, its Spanish name in Spanish."""
    return tr(part, PART_ES[part])


def num(fmt, *v):
    """A number (or several) in a text: decimal point in English, decimal comma in Spanish."""
    s = fmt % v
    return s.replace(".", ",") if LANG == "es" else s
PART_COLOUR = {"head": (0.95, 0.25, 0.20), "face": (0.95, 0.80, 0.10), "neck": (0.20, 0.80, 0.30),
               "back": (0.25, 0.45, 0.95), "wrist_left": (0.85, 0.30, 0.90), "wrist_right": (0.10, 0.80, 0.85),
               "waist": (0.95, 0.55, 0.10)}

# Joint positions of the reference body (metres, the modder's axes: Y up, +Z front, +X the character's left), from the
# numbers of the reference skeleton (game units / 10, y and z negated). Only points: the shapes around them are ours.
J = {
    "waist": (0.0, 1.009, 0.061), "belly": (0.0, 1.144, 0.052), "chest": (0.0, 1.314, 0.044),
    "neck": (0.0, 1.528, -0.013), "head": (0.0, 1.625, 0.014),
    "clav_l": (0.033, 1.494, 0.035), "shoulder_l": (0.248, 1.457, -0.028), "elbow_l": (0.500, 1.445, -0.023),
    "wrist_l": (0.737, 1.454, -0.026),
    "thigh_l": (0.095, 0.988, 0.054), "knee_l": (0.147, 0.582, 0.012), "ankle_l": (0.200, 0.107, -0.037),
}
for k in list(J):
    if k.endswith("_l"):
        x, y, z = J[k]
        J[k[:-2] + "_r"] = (-x, y, z)

# 5 x 7 letters for the labels (rows top to bottom).
FONT = {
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
    "0": "01110 10001 10011 10101 11001 10001 01110", "1": "00100 01100 00100 00100 00100 00100 01110",
    "2": "01110 10001 00001 00010 00100 01000 11111", "3": "11110 00001 00001 01110 00001 00001 11110",
    "4": "00010 00110 01010 10010 11111 00010 00010", "5": "11111 10000 11110 00001 00001 10001 01110",
    "6": "00110 01000 10000 11110 10001 10001 01110", "7": "11111 00001 00010 00100 01000 01000 01000",
    "8": "01110 10001 10001 01110 10001 10001 01110", "9": "01110 10001 10001 01111 00001 00010 01100",
    "+": "00000 00100 00100 11111 00100 00100 00000", "-": "00000 00000 00000 11111 00000 00000 00000",
    "=": "00000 00000 11111 00000 11111 00000 00000", ".": "00000 00000 00000 00000 00000 01100 01100",
    ",": "00000 00000 00000 00000 01100 00100 01000", ":": "00000 01100 01100 00000 01100 01100 00000",
    "(": "00010 00100 01000 01000 01000 00100 00010", ")": "01000 00100 00010 00010 00010 00100 01000",
    "_": "00000 00000 00000 00000 00000 00000 11111",
    "/": "00001 00010 00010 00100 01000 01000 10000", " ": "00000 00000 00000 00000 00000 00000 00000",
    # (part 296b) the Spanish letters: 9 rows (Ñ: 10), the accent / tilde on the rows ABOVE the letter's usual 7 (the
    # letter keeps its full height; the two rows go into the space between lines)
    "Á": "00010 00100 01110 10001 10001 11111 10001 10001 10001",
    "É": "00010 00100 11111 10000 10000 11110 10000 10000 11111",
    "Í": "00010 00100 01110 00100 00100 00100 00100 00100 01110",
    "Ó": "00010 00100 01110 10001 10001 10001 10001 10001 01110",
    "Ú": "00010 00100 10001 10001 10001 10001 10001 10001 01110",
    "Ü": "00000 01010 10001 10001 10001 10001 10001 10001 01110",
    "Ñ": "01101 10010 00000 10001 10001 11001 10101 10011 10001 10001",   # the tilde one row higher
}


class Scene:
    """A list of named objects (one mesh, one material each) written as one .glb. No textures, no UVs."""

    def __init__(self):
        self.objects = []
        self.materials = []
        self.mat_index = {}

    def material(self, name, rgb, alpha=1.0):
        if name not in self.mat_index:
            m = {"name": name, "doubleSided": True,
                 "pbrMetallicRoughness": {"baseColorFactor": [rgb[0], rgb[1], rgb[2], alpha], "metallicFactor": 0.0,
                                          "roughnessFactor": 0.9}}
            if alpha < 1.0:
                m["alphaMode"] = "BLEND"
            self.mat_index[name] = len(self.materials)
            self.materials.append(m)
        return self.mat_index[name]

    def add(self, name, mat, mesh, extras=None):
        pos, nrm, idx = mesh
        if idx:
            self.objects.append((name, mat, pos, nrm, idx, extras))

    def write(self, path, offset=(0.0, 0.0, 0.0)):
        nodes, meshes, accessors, views = [], [], [], []
        binary = b""

        def blob(data, target):
            nonlocal binary
            views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data), "target": target})
            binary += data + b"\0" * ((4 - len(data) % 4) % 4)
            return len(views) - 1

        for name, mat, pos, nrm, idx, extras in self.objects:
            p = [(x - offset[0], y - offset[1], z - offset[2]) for x, y, z in pos]
            lo = [min(v[k] for v in p) for k in range(3)]
            hi = [max(v[k] for v in p) for k in range(3)]
            a0 = len(accessors)
            accessors.append({"bufferView": blob(b"".join(struct.pack("<3f", *v) for v in p), 34962),
                              "componentType": 5126, "count": len(p), "type": "VEC3", "min": lo, "max": hi})
            accessors.append({"bufferView": blob(b"".join(struct.pack("<3f", *v) for v in nrm), 34962),
                              "componentType": 5126, "count": len(nrm), "type": "VEC3"})
            fmt = "<%dH" % len(idx) if len(p) < 65536 else "<%dI" % len(idx)
            accessors.append({"bufferView": blob(struct.pack(fmt, *idx), 34963),
                              "componentType": 5123 if len(p) < 65536 else 5125, "count": len(idx), "type": "SCALAR"})
            meshes.append({"name": name, "primitives": [{"attributes": {"POSITION": a0, "NORMAL": a0 + 1},
                                                         "indices": a0 + 2, "material": mat}]})
            node = {"name": name, "mesh": len(meshes) - 1}
            if extras:
                node["extras"] = extras
            nodes.append(node)
        doc = {"asset": {"version": "2.0", "generator": tr("BT3 Tag Team modder template (part 252)",
                                                           "Plantilla para modders de BT3 Tag Team (parte 252)"),
                         "copyright": tr("Generic mannequin made from numbers; no game asset.",
                                         "Maniquí genérico hecho con números; nada del juego.")},
               "scene": 0, "scenes": [{"name": "template", "nodes": list(range(len(nodes)))}],
               "nodes": nodes, "meshes": meshes, "materials": self.materials, "accessors": accessors,
               "bufferViews": views, "buffers": [{"byteLength": len(binary)}]}
        js = json.dumps(doc, separators=(",", ":"), sort_keys=True).encode()
        js += b" " * ((4 - len(js) % 4) % 4)
        total = 12 + 8 + len(js) + 8 + len(binary)
        with open(path, "wb") as f:
            f.write(struct.pack("<4sII", b"glTF", 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js
                    + struct.pack("<II", len(binary), 0x004E4942) + binary)


# ------------------------------------------------------------------------------------------------ shapes
def merge(*meshes):
    pos, nrm, idx = [], [], []
    for p, n, i in meshes:
        base = len(pos)
        pos += p
        nrm += n
        idx += [base + k for k in i]
    return pos, nrm, idx


def box(lo, hi):
    pos, nrm, idx = [], [], []
    for axis in range(3):
        for sign in (-1, 1):
            n = [0.0, 0.0, 0.0]
            n[axis] = float(sign)
            u, v = (axis + 1) % 3, (axis + 2) % 3
            base = len(pos)
            for a, b in ((0, 0), (1, 0), (1, 1), (0, 1)):
                p = [0.0, 0.0, 0.0]
                p[axis] = hi[axis] if sign > 0 else lo[axis]
                p[u] = hi[u] if a else lo[u]
                p[v] = hi[v] if b else lo[v]
                pos.append(tuple(p))
                nrm.append(tuple(n))
            idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    return pos, nrm, idx


def ellipsoid(c, r, seg=16, rings=10):
    pos, nrm, idx = [], [], []
    for i in range(rings + 1):
        th = math.pi * i / rings
        for j in range(seg + 1):
            ph = 2 * math.pi * j / seg
            n = (math.sin(th) * math.cos(ph), math.cos(th), math.sin(th) * math.sin(ph))
            pos.append((c[0] + r[0] * n[0], c[1] + r[1] * n[1], c[2] + r[2] * n[2]))
            m = (n[0] / r[0], n[1] / r[1], n[2] / r[2])
            l = math.sqrt(sum(x * x for x in m)) or 1.0
            nrm.append((m[0] / l, m[1] / l, m[2] / l))
    for i in range(rings):
        for j in range(seg):
            a = i * (seg + 1) + j
            b = a + seg + 1
            idx += [a, b, a + 1, a + 1, b, b + 1]
    return pos, nrm, idx


def cylinder(p0, p1, r, seg=10):
    d = [p1[k] - p0[k] for k in range(3)]
    l = math.sqrt(sum(x * x for x in d))
    d = [x / l for x in d]
    t = [0.0, 1.0, 0.0] if abs(d[1]) < 0.9 else [1.0, 0.0, 0.0]
    u = [d[1] * t[2] - d[2] * t[1], d[2] * t[0] - d[0] * t[2], d[0] * t[1] - d[1] * t[0]]
    ul = math.sqrt(sum(x * x for x in u))
    u = [x / ul for x in u]
    v = [d[1] * u[2] - d[2] * u[1], d[2] * u[0] - d[0] * u[2], d[0] * u[1] - d[1] * u[0]]
    pos, nrm, idx = [], [], []
    for end in (p0, p1):
        for j in range(seg + 1):
            a = 2 * math.pi * j / seg
            n = [math.cos(a) * u[k] + math.sin(a) * v[k] for k in range(3)]
            pos.append(tuple(end[k] + r * n[k] for k in range(3)))
            nrm.append(tuple(n))
    for j in range(seg):
        idx += [j, seg + 1 + j, j + 1, j + 1, seg + 1 + j, seg + 2 + j]
    caps = [ellipsoid(p0, (r, r, r), seg, 6), ellipsoid(p1, (r, r, r), seg, 6)]  # rounded ends
    return merge((pos, nrm, idx), *caps)


def text(s, origin, size, plane="xy"):
    """Flat letters (5 x 7 cells of `size` metres) reading left to right along +X, up = +Y, facing +Z (the front);
    plane "zy": reading along -Z on the +X side (for labels seen from the character's left)."""
    quads = []
    x0 = 0.0
    for ch in s.upper():
        if LANG == "es" and ch not in FONT:
            raise ValueError("no letter %r in FONT" % ch)
        rows = FONT.get(ch, FONT[" "]).split()
        for r, row in enumerate(rows, 7 - len(rows)):     # r < 0: the rows above the letter (Spanish accents)
            c = 0
            while c < 5:
                if row[c] == "1":
                    e = c
                    while e < 5 and row[e] == "1":
                        e += 1
                    quads.append((x0 + c * size, x0 + e * size, -(r + 1) * size, -r * size))
                    c = e
                else:
                    c += 1
        x0 += 6 * size
    pos, nrm, idx = [], [], []
    for a, b, y0, y1 in quads:
        base = len(pos)
        for px, py in ((a, y0), (b, y0), (b, y1), (a, y1)):
            if plane == "xy":
                pos.append((origin[0] + px, origin[1] + py, origin[2]))
                nrm.append((0.0, 0.0, 1.0))
            else:
                pos.append((origin[0], origin[1] + py, origin[2] - px))
                nrm.append((1.0, 0.0, 0.0))
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    return pos, nrm, idx


def text_width(s, size):
    return len(s) * 6 * size - size


# ------------------------------------------------------------------------------------------------- scene
def mannequin(scene):
    """A generic body of simple shapes on the reference joints: grey, a little transparent so the zones inside show."""
    m = scene.material(tr("mannequin (generic, not a game model)", "maniquí (genérico, no es un modelo del juego)"),
                       (0.62, 0.62, 0.66), 0.85)
    j = J
    parts = [
        ellipsoid((0.0, 1.671, 0.008), (0.135, 0.150, 0.140)),                  # head
        ellipsoid((0.0, 1.640, 0.120), (0.035, 0.030, 0.040)),                  # nose: shows the front
        cylinder((0.0, 1.47, 0.0), (0.0, 1.58, 0.0), 0.055),                    # neck
        ellipsoid((0.0, 1.36, 0.0), (0.175, 0.16, 0.115)),                      # chest
        ellipsoid((0.0, 1.17, 0.015), (0.145, 0.13, 0.10)),                     # belly
        ellipsoid((0.0, 0.99, 0.02), (0.165, 0.10, 0.115)),                     # hips
    ]
    for s in ("l", "r"):
        sx = 1 if s == "l" else -1
        parts += [
            cylinder(j["clav_" + s], j["shoulder_" + s], 0.06),
            cylinder(j["shoulder_" + s], j["elbow_" + s], 0.052),
            cylinder(j["elbow_" + s], j["wrist_" + s], 0.042),
            box((sx * 0.75 if sx > 0 else -0.90, 1.43, -0.07), (0.90 if sx > 0 else -0.75, 1.475, 0.05)),  # hand (palm down)
            box((sx * 0.80 if sx > 0 else -0.84, 1.43, 0.04), (0.84 if sx > 0 else -0.80, 1.46, 0.10)),    # thumb, toward the front
            cylinder(j["thigh_" + s], j["knee_" + s], 0.075),
            cylinder(j["knee_" + s], j["ankle_" + s], 0.055),
            box((sx * 0.15 if sx > 0 else -0.25, 0.0, -0.08), (0.25 if sx > 0 else -0.15, 0.08, 0.16)),    # foot, toes to the front
        ]
    scene.add(tr("MANNEQUIN generic body (from numbers, not a game model)",
                 "MANIQUÍ cuerpo genérico (hecho con números, no es un modelo del juego)"), m, merge(*parts))


def zone(scene, part, solid=True, label=True):
    zmin, zmax = ac.ZONES[part]
    a = ac.ANCHORS[part]
    lo = [zmin[k] + a[k] for k in range(3)]
    hi = [zmax[k] + a[k] for k in range(3)]
    col = PART_COLOUR[part]
    size = [zmax[k] - zmin[k] for k in range(3)]
    if LANG == "es":
        extras = {"parte": PART_ES[part], "nodo_del_ancla": "0x%02X" % ac.PARTS[part][1], "ancla_m": list(a),
                  "zona_desde_m_alrededor_del_ancla": list(zmin), "zona_hasta_m_alrededor_del_ancla": list(zmax),
                  "tamaño_máximo_m": [round(x, 3) for x in size]}
        name = "ZONA %s - máximo %s x %s x %s m (X x Y x Z)" % (pname(part), num("%.2f", size[0]), num("%.2f", size[1]),
                                                               num("%.2f", size[2]))
    else:
        extras = {"part": part, "anchor_node": "0x%02X" % ac.PARTS[part][1], "anchor_m": list(a),
                  "zone_min_m_around_anchor": list(zmin), "zone_max_m_around_anchor": list(zmax),
                  "max_size_m": [round(x, 3) for x in size]}
        name = "ZONE %s - max %.2f x %.2f x %.2f m (X x Y x Z)" % (part, size[0], size[1], size[2])
    if solid:
        scene.add(name, scene.material(tr("zone ", "zona ") + pname(part), col, 0.28), box(lo, hi), extras)
    # the edges, opaque, so the limits read even from inside
    t = 0.004
    edges = []
    for k in range(3):
        u, v = (k + 1) % 3, (k + 2) % 3
        for a_ in (lo[u], hi[u]):
            for b_ in (lo[v], hi[v]):
                elo = [0.0] * 3
                ehi = [0.0] * 3
                elo[k], ehi[k] = lo[k], hi[k]
                elo[u], ehi[u] = a_ - t, a_ + t
                elo[v], ehi[v] = b_ - t, b_ + t
                edges.append(box(elo, ehi))
    edge_mat = tr("zone edge ", "borde de la zona ") + pname(part)
    scene.add(tr("ZONE EDGES %s", "BORDES DE LA ZONA %s") % pname(part), scene.material(edge_mat, col), merge(*edges),
              extras)
    if label:
        s = 0.006
        txt = tr(PART_TITLE[part], PART_ES[part].upper())
        scene.add(tr("LABEL %s", "ETIQUETA %s") % pname(part), scene.material(edge_mat, col),
                  text(txt, (lo[0], hi[1] + 9 * s, hi[2] + 0.002), s))
        txt2 = tr("MAX %.2f X %.2f X %.2f M" % tuple(size),
                  "MÁXIMO %s X %s X %s M" % tuple(num("%.2f", x) for x in size))
        scene.add(tr("LABEL %s size", "ETIQUETA %s tamaño") % pname(part), scene.material(edge_mat, col),
                  text(txt2, (lo[0], hi[1] + 18 * s + 0.004, hi[2] + 0.002), s * 0.6))


def anchor(scene, part, axes_len=0.10):
    a = ac.ANCHORS[part]
    r = 0.012
    scene.add(tr("ANCHOR %s (node 0x%02X) = origin of a %s piece" % (part, ac.PARTS[part][1], part),
                 "ANCLA %s (nodo 0x%02X) = origen de una pieza de %s" % (pname(part), ac.PARTS[part][1], pname(part))),
              scene.material(tr("anchor point", "punto ancla"), (1.0, 0.95, 0.1)), ellipsoid(a, (r, r, r), 8, 6),
              {"part": part, "anchor_m": list(a)} if LANG != "es" else {"parte": PART_ES[part], "ancla_m": list(a)})
    t = 0.0035
    ax = [(tr("AXIS +X = the character's LEFT", "EJE +X = la IZQUIERDA del personaje"), (1, 0, 0), (0.9, 0.1, 0.1)),
          (tr("AXIS +Y = UP", "EJE +Y = ARRIBA"), (0, 1, 0), (0.1, 0.8, 0.1)),
          (tr("AXIS +Z = FRONT (where the character looks)", "EJE +Z = FRENTE (hacia donde mira el personaje)"), (0, 0, 1),
           (0.15, 0.3, 1.0))]
    for name, d, col in ax:
        lo = [a[k] - t + (0 if d[k] == 0 else 0) for k in range(3)]
        hi = [a[k] + t + d[k] * axes_len for k in range(3)]
        scene.add("%s (%s)" % (name, pname(part)), scene.material(name.split(" = ")[0], col), box(lo, hi))


def eye_line(scene):
    """(part 258) Where the eyes are on the reference body: level with the head's anchor (measured 0.00..+0.01 m), the
    face's surface reaching about +0.13 m in front. A thin bar in front of the face and the word EYES beside it."""
    a = ac.ANCHORS["head"]
    y, z = a[1] + 0.005, a[2] + 0.14
    m = scene.material(tr("eye line", "línea de los ojos"), (0.02, 0.02, 0.02))
    k = scene.material(tr("ruler", "regla"), (0.05, 0.05, 0.05))
    scene.add(tr("EYE LINE (eyes level with the head anchor, +0.005 m; face surface about +0.13 m in front)",
                 "LÍNEA DE LOS OJOS (los ojos a la altura del ancla de la cabeza, +0,005 m; la cara llega a unos "
                 "+0,13 m hacia adelante)"), m,
              box((a[0] - 0.11, y - 0.0025, z), (a[0] + 0.11, y + 0.0025, z + 0.004)))
    scene.add(tr("LABEL eyes", "ETIQUETA ojos"), k, text(tr("EYES", "OJOS"), (a[0] + 0.12, y + 0.014, z), 0.004))


def belt_line(scene):
    """(part 268) Where a belt goes on the reference body: its sash, measured on the model's own mesh, is a band 0.116 to
    0.192 m ABOVE the waist anchor (the hip joint), 0.172 m half-width, 0.13 m half-depth. A thin black ring at +0.154 m
    around it and the word BELT beside it."""
    a = ac.ANCHORS["waist"]
    y = a[1] + 0.154
    m = scene.material(tr("belt line", "línea del cinturón"), (0.02, 0.02, 0.02))
    k = scene.material(tr("ruler", "regla"), (0.05, 0.05, 0.05))
    bars = []
    for i in range(32):
        t0, t1 = 2 * math.pi * i / 32, 2 * math.pi * (i + 1) / 32
        x0, z0 = 0.185 * math.sin(t0), 0.145 * math.cos(t0)
        x1, z1 = 0.185 * math.sin(t1), 0.145 * math.cos(t1)
        bars.append(box((a[0] + min(x0, x1) - 0.002, y - 0.0025, a[2] + 0.005 + min(z0, z1) - 0.002),
                        (a[0] + max(x0, x1) + 0.002, y + 0.0025, a[2] + 0.005 + max(z0, z1) + 0.002)))
    scene.add(tr("BELT LINE (the reference sash: +0.116..+0.192 m above the waist anchor; line at +0.154 m)",
                 "LÍNEA DEL CINTURÓN (la faja de referencia: de +0,116 a +0,192 m por encima del ancla de la cintura; "
                 "línea a +0,154 m)"), m, merge(*bars))
    scene.add(tr("LABEL belt", "ETIQUETA cinturón"), k,
              text(tr("BELT", "CINTURÓN"), (a[0] + 0.21, y + 0.014, a[2] + 0.005), 0.004))


def ruler(scene, x, z, y0, y1, step, label_every, unit, origin_y=0.0, size=0.005):
    """A vertical ruler from y0 to y1 with ticks every `step` m; labels every `label_every` m in `unit` ("M" or "CM"),
    measured from origin_y."""
    black = scene.material(tr("ruler", "regla"), (0.05, 0.05, 0.05))
    white = scene.material(tr("ruler light", "regla clara"), (0.95, 0.95, 0.95))
    scene.add(tr("RULER bar", "REGLA barra"), white, box((x - 0.004, y0, z - 0.004), (x + 0.004, y1, z + 0.004)))
    ticks, labels = [], []
    n = int(round((y1 - y0) / step))
    for i in range(n + 1):
        y = y0 + i * step
        long_ = abs(((y - origin_y) / label_every) - round((y - origin_y) / label_every)) < 1e-6
        ln = 0.05 if long_ else 0.025
        ticks.append(box((x, y - 0.0025, z - 0.003), (x + ln, y + 0.0025, z + 0.003)))
        if long_:
            v = y - origin_y
            s = (num("%.1f", v) + " M") if unit == "M" else ("%+d CM" % round(v * 100) if abs(v) > 1e-6 else "0")
            labels.append(text(s, (x + 0.06, y + 3.5 * size, z), size))
    scene.add(tr("RULER ticks every %s m", "REGLA marcas cada %s m") % num("%g", step), black, merge(*ticks))
    scene.add(tr("RULER labels (%s)", "REGLA números (%s)") % unit, black, merge(*labels))


def limits_panel(scene, origin, size=0.006):
    lines = [
        "LÍMITES DE UNA PIEZA (LOS REVISA COMPROBAR.BAT)",
        "MÁXIMO 600 PUNTOS (UNOS 300 A 500 TRIÁNGULOS)",
        "MÁXIMO 32 KB DE DIBUJO",
        "1 TEXTURA PNG: LADOS DE 8 A 256, POTENCIA DE 2",
        "RECOMENDADO 128 X 128, 256 COLORES, SIN TRANSPARENCIA",
        "UN MATERIAL, CON MAPA UV, SIN ESQUELETO",
        "1 M = 10 UNIDADES DEL JUEGO. ORIGEN = PUNTO ANCLA",
        "+Y ARRIBA, +Z FRENTE, +X IZQUIERDA DEL PERSONAJE",
    ] if LANG == "es" else [
        "LIMITS OF A PIECE (CONVERTER: ACC_CONVERT.PY --CHECK)",
        "600 STRIP VERTICES MAX (ABOUT 300-500 TRIANGLES)",
        "32 KB DRAWING CHAIN MAX",
        "1 TEXTURE PNG: SIDES 8 TO 256, POWER OF 2",
        "128 X 128 RECOMMENDED, 256 COLOURS, OPAQUE",
        "ONE MATERIAL, UV MAP NEEDED, NO ARMATURE",
        "1 M = 10 GAME UNITS. ORIGIN = ANCHOR POINT",
        "+Y UP, +Z FRONT, +X CHARACTER LEFT",
    ]
    m = scene.material(tr("limits text", "texto de los límites"), (0.05, 0.05, 0.05))
    meshes = [text(l, (origin[0], origin[1] - i * 10 * size, origin[2]), size) for i, l in enumerate(lines)]
    scene.add(tr("LIMITS (text): 600 strip vertices, 32 KB chain, texture 8..256 (128 recommended), 256 colours",
                 "LÍMITES (texto): 600 puntos, 32 KB de dibujo, textura de 8 a 256 (128 recomendado), 256 colores"), m,
              merge(*meshes))


def reference_scene():
    sc = Scene()
    mannequin(sc)
    for p in ac.PARTS:
        zone(sc, p, solid=True, label=True)
        anchor(sc, p, 0.08)
    eye_line(sc)
    belt_line(sc)
    ruler(sc, 1.05, 0.0, 0.0, 2.0, 0.05, 0.5, "M")
    limits_panel(sc, (-0.95, 2.75, 0.0))
    sc.add("FRONT arrow (the character looks toward +Z)", sc.material("AXIS +Z", (0.15, 0.3, 1.0)),
           merge(box((-0.01, 0.002, 0.25), (0.01, 0.01, 0.55)), box((-0.05, 0.002, 0.50), (0.05, 0.01, 0.52))))
    sc.add("LABEL front", sc.material("AXIS +Z", (0.15, 0.3, 1.0)), text("FRONT +Z", (-0.25, 0.06, 0.60), 0.01))
    sc.add("GROUND (Y = 0)", sc.material("ground", (0.85, 0.85, 0.80), 0.5), box((-1.0, -0.01, -0.6), (1.0, 0.0, 0.7)))
    return sc


def part_scene(part):
    """The whole body with only THIS part's zone, its anchor and axes, a ruler in centimetres around the anchor, the
    limits; written moved so the anchor point is the origin."""
    sc = Scene()
    mannequin(sc)
    zone(sc, part, solid=True, label=True)
    anchor(sc, part, 0.10)
    if part in ("head", "face"):
        eye_line(sc)
    if part == "waist":
        belt_line(sc)
    a = ac.ANCHORS[part]
    zmin, zmax = ac.ZONES[part]
    rx = a[0] + max(zmax[0], 0.0) + 0.12
    ruler(sc, rx, a[2], a[1] + min(zmin[1], -0.10) - 0.05, a[1] + max(zmax[1], 0.10) + 0.05, 0.01, 0.10, "CM", a[1], 0.004)
    top = a[1] + max(zmax[1], 0.2)
    limits_panel(sc, (a[0] - 0.50, top + 0.58, a[2]), 0.005)
    title = tr("TEMPLATE %s: MODEL AT THE ORIGIN, INSIDE THE COLOURED ZONE" % PART_TITLE[part],
               "PLANTILLA %s: MODELÁ EN EL ORIGEN, ADENTRO DE LA ZONA DE COLOR" % PART_ES[part].upper())
    sc.add(tr("TITLE", "TÍTULO"), sc.material(tr("limits text", "texto de los límites"), (0.05, 0.05, 0.05)),
           text(title, (a[0] - 0.50, top + 0.66, a[2]), 0.005))
    return sc, a


def main_es(out):
    """(part 296b) The 7 templates with every text in Spanish: template_<part>_es.glb (the rest as in English)."""
    global LANG
    os.makedirs(out, exist_ok=True)
    LANG = "es"
    try:
        for p in ac.PARTS:
            sc, a = part_scene(p)
            sc.write(os.path.join(out, "template_%s_es.glb" % p), offset=a)
    finally:
        LANG = "en"
    print("written in %s: template_<part>_es.glb x %d" % (out, len(ac.PARTS)))


def main(out):
    os.makedirs(out, exist_ok=True)
    reference_scene().write(os.path.join(out, "mannequin_reference.glb"))
    for p in ac.PARTS:
        sc, a = part_scene(p)
        sc.write(os.path.join(out, "template_%s.glb" % p), offset=a)
        meta = {"version": 1, "name": "My %s piece" % p.replace("_", " "), "author": "your name", "part": p,
                "model": "my_%s_piece.glb" % p, "texture": "my_%s_piece.png" % p}
        with open(os.path.join(out, "sample_%s.json" % p), "w", newline="\n") as f:
            f.write(json.dumps(meta, indent=2) + "\n")
    print("written in %s: mannequin_reference.glb, template_<part>.glb x %d, sample_<part>.json x %d"
          % (out, len(ac.PARTS), len(ac.PARTS)))


if __name__ == "__main__":
    target = sys.argv[1] if len(sys.argv) > 1 else HERE
    main(target)        # the English files, as before
    main_es(target)     # (part 296b) and the Spanish templates
