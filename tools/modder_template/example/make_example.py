#!/usr/bin/env python3
"""The template's worked example (part 252): a pair of round glasses for the FACE part, modelled on the template's
numbers (origin = the head's anchor point; the eyes are level with it, the face's surface about 0.13 m ahead of it), written as a modder would deliver it: glasses.glb + glasses.png + glasses.json. Made from numbers only.

Usage: python3 tools/modder_template/example/make_example.py [out_dir]
Then:  python3 tools/acc_convert.py --check <out_dir>/glasses.json     (and without --check to convert)
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "acc_samples"))
import make_samples as ms  # noqa: E402  (tools/acc_samples: the small glTF / PNG / JSON writers)


def ring(cx, cy, cz, R, r, seg, sides, u0, u1):
    """A torus facing +Z (its hole along Z) around (cx, cy, cz)."""
    pos, nrm, uv, idx = [], [], [], []
    for i in range(seg + 1):
        a = 2 * math.pi * i / seg
        ca, sa = math.cos(a), math.sin(a)
        for j in range(sides + 1):
            b = 2 * math.pi * j / sides
            cb, sb = math.cos(b), math.sin(b)
            pos.append((cx + (R + r * cb) * ca, cy + (R + r * cb) * sa, cz + r * sb))
            nrm.append((cb * ca, cb * sa, sb))
            uv.append((u0 + (u1 - u0) * i / seg, j / sides))
    for i in range(seg):
        for j in range(sides):
            a0 = i * (sides + 1) + j
            a1 = a0 + sides + 1
            idx += [a0, a1, a0 + 1, a0 + 1, a1, a1 + 1]
    return pos, nrm, uv, idx


def bar(p0, p1, t, u):
    """A thin square bar from p0 to p1 (thickness t), all its UVs at u (one colour)."""
    d = [p1[k] - p0[k] for k in range(3)]
    l = math.sqrt(sum(x * x for x in d))
    d = [x / l for x in d]
    a = [0.0, 1.0, 0.0] if abs(d[1]) < 0.9 else [1.0, 0.0, 0.0]
    s = [d[1] * a[2] - d[2] * a[1], d[2] * a[0] - d[0] * a[2], d[0] * a[1] - d[1] * a[0]]
    sl = math.sqrt(sum(x * x for x in s))
    s = [x / sl for x in s]
    v = [d[1] * s[2] - d[2] * s[1], d[2] * s[0] - d[0] * s[2], d[0] * s[1] - d[1] * s[0]]
    pos, nrm, uv, idx = [], [], [], []
    for n in (s, v, [-x for x in s], [-x for x in v]):
        base = len(pos)
        w = [n[1] * d[2] - n[2] * d[1], n[2] * d[0] - n[0] * d[2], n[0] * d[1] - n[1] * d[0]]
        for e, sw in ((p0, -1), (p0, 1), (p1, 1), (p1, -1)):
            pos.append(tuple(e[k] + (n[k] + sw * w[k]) * t / 2 for k in range(3)))
            nrm.append(tuple(n))
            uv.append((u, 0.5))
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    return pos, nrm, uv, idx


def main(out):
    os.makedirs(out, exist_ok=True)
    # (part 258) measured on the reference body: the eyes are level with the head's anchor (0.00..+0.01 m), the face's
    # surface reaches about +0.13 m in front; they were 3 cm too high (0.035) and the lenses touched the hairline.
    eye_y, front_z, eye_x, lens = 0.005, 0.145, 0.048, 0.034
    meshes = [
        ring(-eye_x, eye_y, front_z, lens, 0.006, 16, 5, 0.0, 0.5),   # the character's right lens frame (-X)
        ring(eye_x, eye_y, front_z, lens, 0.006, 16, 5, 0.0, 0.5),    # left lens frame (+X)
        bar((-eye_x + lens, eye_y + 0.008, front_z), (eye_x - lens, eye_y + 0.008, front_z), 0.008, 0.75),  # bridge
        bar((-eye_x - lens - 0.004, eye_y, front_z), (-0.125, eye_y + 0.005, 0.010), 0.007, 0.75),  # temples, back to the ears
        bar((eye_x + lens + 0.004, eye_y, front_z), (0.125, eye_y + 0.005, 0.010), 0.007, 0.75),
    ]
    pos, nrm, uv, idx = [], [], [], []
    for p, n, u, i in meshes:
        base = len(pos)
        pos += p
        nrm += n
        uv += u
        idx += [base + k for k in i]
    W = H = 32
    rgb = bytearray()
    for y in range(H):
        for x in range(W):
            if x < W // 2:   # frames: dark red with a lighter stripe
                c = (150, 30, 30) if (y // 4) % 2 else (190, 60, 50)
            else:            # bridge and temples: gold
                c = (200, 160, 40)
            rgb += bytes(c)
    ms.write_png(os.path.join(out, "glasses.png"), W, H, rgb)
    ms.write_glb(os.path.join(out, "glasses.glb"), "glasses", pos, nrm, uv, idx, "glasses.png")
    ms.write_json(os.path.join(out, "glasses.json"), "Round glasses (example)", "face", "glasses")
    # the JSON's author says what it is
    p = os.path.join(out, "glasses.json")
    text = open(p).read().replace("Tag Team part 251 (test piece)", "template example (part 252)")
    open(p, "w", newline="\n").write(text)
    print("written: glasses.glb / .png / .json in %s" % out)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else HERE)
