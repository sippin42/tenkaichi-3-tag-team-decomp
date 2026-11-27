#!/usr/bin/env python3
"""Accessories F3 (part 264): the per-character fit table. For each of the 161 characters (each form is its own id) and
each of the 7 parts, a SCALE and an OFFSET that move a piece made on the reference body (Goku (Early), id 0) onto that
character: v' = s * v + d, in the anchor node's own axes, game units (up = -y, front = -z). Computed automatically from the
character's own model data (costume 0: node joint positions and the mesh boxes of the head, face, neck, chest, wrists and
waist nodes; the numbers of ACCESSORIES_BONES_RECON.md appendix A), plus a short list of manual corrections (MANUAL).

Reproducible: the same game data gives the same table, byte for byte. Read-only on the game files; only numbers go out.

Usage: python3 tools/acc_fit.py <gamedata/pzs3us1 folder> > port/src/bt3_accessory_fit.h
       python3 tools/acc_fit.py <folder> --report          (one line per character: the measures, the fit, the flags)
"""
import math
import os
import struct
import sys

PARTS = ("head", "face", "neck", "back", "wrist_left", "wrist_right", "waist")
ANCHOR = {"head": 0x2F, "face": 0x2F, "neck": 0x2E, "back": 0x11, "wrist_left": 0x23, "wrist_right": 0x15, "waist": 0x03}
CHARAS = 161
S_MIN, S_MAX = 0.35, 5.0
SKULL_K = 2.13   # skull top above the face centre, in face heights (Goku (Early): (1.98 + 0.15) / 1.00)

# Characters whose fit is a guess: the sheet marks them for the user. (Appendix A / section 1.5 of the recon.)
NONHUMAN = {120: "Wheelo (no forearms / wrists shown)", 137: "Janemba (giant, odd head)", 139: "Hildegarn (giant)",
            152: "Pilaf Machine (no head: a machine)", 153: "Pilaf Machine Fusion (machine)"}

# (part accfit) Manual head / face SIZE: the face-mesh rule over-sizes a few heads (Tien's face mesh holds his third eye):
# chara -> (scale for head and face, reason). The heights and depths are then computed with that scale, as usual.
HEAD_SCALE = {
    27: (1.0, "Tien: the face mesh is tall (third eye): 1.23 made hats and glasses far too big; 1.0 = the width of his eyes' band"),
}

# Manual corrections after looking at the sheet: (chara, part) -> dict of s / dx / dy / dz (game units) to REPLACE the
# automatic value, with the reason. Empty at first; filled from the user's / agent's review of the sheet.
MANUAL = {
    (27, "waist"): {"s": 1.02, "dy": 0.05, "why": "Tien: the hip joints are close, the automatic 0.63 left the belt inside his sash"},
    (7, "waist"): {"s": 0.72, "dy": 0.29, "why": "Kid Goku (GT): a little larger, as loose as on the others"},
    (137, "waist"): {"s": 9.5, "dy": 9.6, "dz": -1.5, "why": "Janemba: the automatic 5.0 (the clamp) left it inside his belly; now around its lower part, over the shorts"},
    # (part accfit) back: the distance to the back, from the real back surface (the spine band of the torso meshes 0x10-0x12,
    # 1 u under .. 1.5 u over the chest joint, |x| < 0.8 u; the reference's is 2.12 u behind the joint), where the automatic
    # chest-box value left a back piece floating or sunk by more than ~0.4 u and the viewer showed it
    (24, "back"): {"dz": -0.31, "why": "Nail: the back piece floated away from the back (shop batch v1 review); dz = the measured spine surface"},
    (70, "back"): {"dz": -0.86, "why": "Hatchan: the back piece floated away from the back (shop batch v1 review); dz = the measured spine surface"},
    (87, "back"): {"dz": -1.09, "why": "Recoome: the back piece floated away from the back (shop batch v1 review); dz = the measured spine surface"},
    (88, "back"): {"dz": -1.07, "why": "Burter: the back piece floated away from the back (shop batch v1 review); dz = the measured spine surface"},
    (107, "back"): {"dz": 0.42, "why": "Perfect Cell: the back piece sank into the back (shop batch v1 review); dz = the measured spine surface"},
    (108, "back"): {"dz": 0.42, "why": "Super Perfect Cell: the back piece sank into the back (shop batch v1 review); dz = the measured spine surface"},
    (109, "back"): {"dz": 0.55, "why": "Cell Jr: the back piece sank into the back (shop batch v1 review); dz = the measured spine surface"},
    (110, "back"): {"dz": 0.03, "why": "Babidi: the back piece sank into the back (shop batch v1 review); dz = the measured spine surface"},
    (113, "back"): {"dz": -0.37, "why": "Evil Buu: the back piece floated away from the back (shop batch v1 review); dz = the measured spine surface"},
    (118, "back"): {"dz": 1.16, "why": "Garlic Jr: the back piece sank into the back (shop batch v1 review); dz = the measured spine surface"},
    (119, "back"): {"dz": 0.23, "why": "Super Garlic Jr: the back piece sank into the back (shop batch v1 review); dz = the measured spine surface"},
    (127, "back"): {"dz": -0.81, "why": "Cooler Final Form: the back piece floated away from the back (shop batch v1 review); dz = the measured spine surface"},
    (130, "back"): {"dz": -0.81, "why": "Android 13 Fusion: the back piece floated away from the back (shop batch v1 review); dz = the measured spine surface"},
    (140, "back"): {"dz": -0.33, "why": "Baby Vegeta: the back piece floated away from the back (shop batch v1 review); dz = the measured spine surface"},
    (151, "back"): {"dz": -0.58, "why": "Akuman: the back piece floated away from the back (shop batch v1 review); dz = the measured spine surface"},
    (156, "back"): {"dz": 0.86, "why": "Arale: the back piece sank into the back (shop batch v1 review); dz = the measured spine surface"},
}


def read_nodes(path):
    f = open(path, "rb").read()
    u32 = lambda o: struct.unpack_from("<I", f, o)[0]
    m = u32(12) & ~3
    o = m + u32(m + 0x6C)
    nodes = {}
    while True:
        nxt, = struct.unpack_from("<i", f, o)
        _pop, last, _en, node = struct.unpack_from("<4H", f, o + 4)
        org = struct.unpack_from("<3f", f, o + 0x10)
        cen = struct.unpack_from("<3f", f, o + 0x40)
        ext = struct.unpack_from("<3f", f, o + 0x50)
        nodes[node] = (org, cen if nxt > 0x60 else None, ext if nxt > 0x60 else None)
        if last:
            break
        o += nxt
    return nodes


def box(nodes, n, min_ext=0.2):
    """(centre relative to the node's own joint, extent) of node n's mesh, None if it has no real mesh."""
    if n not in nodes or nodes[n][1] is None:
        return None
    org, cen, ext = nodes[n]
    if max(ext) < min_ext:
        return None
    return tuple(cen[k] - org[k] for k in range(3)), ext


def clamp(s):
    return max(S_MIN, min(S_MAX, s))


class Measures:
    def __init__(self, nodes):
        self.n = nodes
        self.head_y = nodes[0x2F][0][1]
        # (the face box relative to the HEAD joint: node 0x30's joint is the head's)
        self.face = box(nodes, 0x30)
        self.head = box(nodes, 0x2F)
        self.neck = box(nodes, 0x2E)
        self.chest = box(nodes, 0x11)
        self.wrist_l = box(nodes, 0x23)
        self.wrist_r = box(nodes, 0x15)
        self.waist = box(nodes, 0x03) or box(nodes, 0x10)
        self.waist_from = 0x03 if box(nodes, 0x03) else 0x10
        j = lambda n: nodes[n][0] if n in nodes else None
        self.shoulders = abs(j(0x21)[0] - j(0x13)[0]) if j(0x21) and j(0x13) else None   # shoulder joints' distance
        self.thighs = abs(j(0x0D)[0] - j(0x09)[0]) if j(0x0D) and j(0x09) else None      # hip joints' distance
        self.hair = any(box(nodes, n) is not None for n in range(0x4F, 0x57))             # hair chain with a mesh

    def waistline(self):
        """The top of the hip mesh (node 0x08) relative to the waist anchor's joint (0x03), game units (up = -y)."""
        if box(self.n, 0x08) is None or 0x03 not in self.n:
            return None
        org, cen, ext = self.n[0x08]
        return cen[1] - ext[1] - self.n[0x03][0][1]

    def face_scale(self, ref):
        return math.sqrt(self.face[1][0] / ref.face[1][0] * self.face[1][1] / ref.face[1][1])

    def head_top(self):
        return -(self.head[0][1] - self.head[1][1]) if self.head is not None else None

    def skull_top(self):
        """The top of the skull above the head joint (game units, up positive): the head node's mesh top, unless the
        character has a hair chain and that mesh stops low over the face (the hair took the top of the head: Super
        Saiyans, Vegeta...): then estimated from the face as on the reference body (centre + SKULL_K face heights)."""
        top = self.head_top()
        if self.face is not None:
            face_top = -self.face[0][1] + self.face[1][1]
            if top is None or (self.hair and top < face_top + 0.6 * self.face[1][1]):
                est = -self.face[0][1] + SKULL_K * self.face[1][1]
                top = est if top is None else max(top, est)
        return top if top is not None else 0.0


def fit(c, m, ref, body):
    """{part: (s, dx, dy, dz)} and the list of flags for character c."""
    out, flags = {}, []
    if c in NONHUMAN:
        flags.append("non-human: " + NONHUMAN[c])
    if body > 2.0:
        flags.append("giant (body scale %.2f)" % body)
    # head / face
    if m.face is not None and ref.face is not None:
        sh = clamp(m.face_scale(ref))
    elif m.head is not None:
        sh = clamp(m.head[1][0] / ref.head[1][0])
        flags.append("no face mesh: head size from the head box")
    else:
        sh = clamp(body)
        flags.append("no head mesh: body scale")
    if c in HEAD_SCALE:
        sh = HEAD_SCALE[c][0]
        flags.append("head / face: manual size (%s)" % HEAD_SCALE[c][1])
    top, top_ref = m.skull_top(), ref.skull_top()
    if m.head is not None and m.head_top() < top - 0.05:
        flags.append("hair: skull top estimated from the face (%.2f over the head node's mesh)" % (top - m.head_top()))
    cz = (m.face or m.head)[0][2] if (m.face or m.head) else 0.0
    cz_ref = (ref.face if m.face else ref.head)[0][2]
    out["head"] = (sh, 0.0, -(top - sh * top_ref), cz - sh * cz_ref)
    if m.face is not None:
        out["face"] = (sh, m.face[0][0] - sh * ref.face[0][0], m.face[0][1] - sh * ref.face[0][1], m.face[0][2] - sh * ref.face[0][2])
    else:
        out["face"] = out["head"]
        flags.append("face: no face mesh, placed like the head")
    # back: the shoulders' width (joints); the back's surface (+z) from the chest mesh where it is believable
    sb = clamp(m.shoulders / ref.shoulders) if m.shoulders and ref.shoulders else clamp(body)
    dz = 0.0
    if m.chest is not None:
        sbox = m.chest[1][0] / ref.chest[1][0]
        if 0.7 * sb <= sbox <= 1.4 * sb and m.chest[1][2] / ref.chest[1][2] <= 1.6 * sb:
            dz = (m.chest[0][2] + m.chest[1][2]) - sb * (ref.chest[0][2] + ref.chest[1][2])
        else:
            flags.append("back: the chest mesh is not a chest (wings, coat, armour...): back surface not used")
    out["back"] = (sb, 0.0, 0.0, dz)
    # neck: between the head's size and the shoulders'
    out["neck"] = (clamp(math.sqrt(sh * sb)), 0.0, 0.0, 0.0)
    # wrists: the wrist mesh's thickness, else the shoulders' width
    for part, b, rb in (("wrist_left", m.wrist_l, ref.wrist_l), ("wrist_right", m.wrist_r, ref.wrist_r)):
        if b is not None:
            out[part] = (clamp((b[1][1] + b[1][2]) / (rb[1][1] + rb[1][2])), 0.0, 0.0, 0.0)
        else:
            out[part] = (sb, 0.0, 0.0, 0.0)
            flags.append("%s: no wrist mesh, the shoulders' scale" % part)
    # waist: the hips' width (the hip joints); the height (part 268): the reference's waistline (the top of the hip mesh,
    # node 0x08: where the trousers end and Goku's sash starts, 0.116 m above the anchor) onto the character's own
    sw = clamp(m.thighs / ref.thighs) if m.thighs and ref.thighs else clamp(body)
    wl, wl_ref = m.waistline(), ref.waistline()
    if wl is not None and wl_ref is not None:
        out["waist"] = (sw, 0.0, wl - sw * wl_ref, 0.0)
    else:
        out["waist"] = (sw, 0.0, 0.0, 0.0)
        flags.append("waist: no hip mesh, the belt's height not fitted")
    for (cc, part), v in MANUAL.items():
        if cc == c:
            s, dx, dy, dz = out[part]
            out[part] = (v.get("s", s), v.get("dx", dx), v.get("dy", dy), v.get("dz", dz))
            flags.append("%s: manual (%s)" % (part, v.get("why", "")))
    return out, flags


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    folder = argv[0]
    report = "--report" in argv
    ms = [Measures(read_nodes(os.path.join(folder, "%05d.bin" % (1423 + 10 * c)))) for c in range(CHARAS)]
    ref = ms[0]
    rows = []
    for c, m in enumerate(ms):
        body = m.head_y / ref.head_y
        f, flags = fit(c, m, ref, body)
        rows.append((f, flags, body))
        if report:
            print("%3d body %.2f | " % (c, body) + " ".join("%s s%.2f d(%.2f %.2f %.2f)" % ((p,) + f[p]) for p in PARTS)
                  + (" | " + "; ".join(flags) if flags else ""))
    if report:
        return 0
    out = ["/* Generated by tools/acc_fit.py from the game's model data (costume 0 of the 161 characters): DO NOT EDIT.",
           "   (part 264, accessories F3) kAccFit[character][part] = { scale, dx, dy, dz } in thousandths: a piece made on the",
           "   reference body (Goku (Early)) is drawn as v' = scale * v + d in the anchor node's own axes, game units (up = -y,",
           "   front = -z). Parts: head, face, neck, back, wrist_left, wrist_right, waist. kAccFitFlags: 1 = the fit is a guess",
           "   (giant, non-human, a mesh missing: see the comment of the row). */",
           "static const short kAccFit[%d][7][4] = {" % CHARAS]
    flagbits = []
    for c, (f, flags, body) in enumerate(rows):
        cells = ", ".join("{%d, %d, %d, %d}" % tuple(int(round(x * 1000)) for x in f[p]) for p in PARTS)
        out.append("    {%s}, /* %d%s */" % (cells, c, (": " + "; ".join(flags)) if flags else ""))
        flagbits.append(1 if flags else 0)
    out.append("};")
    out.append("static const unsigned char kAccFitFlags[%d] = {%s};" % (CHARAS, ", ".join(str(b) for b in flagbits)))
    sys.stdout.write("\n".join(out) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
