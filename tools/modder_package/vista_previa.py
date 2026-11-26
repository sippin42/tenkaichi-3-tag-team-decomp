#!/usr/bin/env python3
"""Accessories, part 296: a PREVIEW picture of a modder's piece on the generic mannequin, for the COMPROBAR tool.

Two views side by side (FRENTE: looking at the character's face; COSTADO: from the character's right, its front to
the right of the picture), the piece in the colours of its own texture, the mannequin in grey, the part's zone as a
frame (green = the piece is inside, red = it sticks out) and the anchor point as a yellow cross. A tiny software
renderer (z-buffer, flat shading); the PNG writer and the letters are acc_sheet.py's. Standard library only.

    render(model_glb, texture_png, part, mannequin_glb_or_None, out_png, title)
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
if not os.path.isfile(os.path.join(HERE, "acc_convert.py")):      # run from the repository: tools/modder_package
    sys.path.insert(1, os.path.dirname(HERE))
import acc_convert as ac  # noqa: E402
from acc_sheet import draw_text, write_png  # noqa: E402

VIEW = 340          # one view, pixels
TOP = 40            # the title strip
LIGHT = (0.35, 0.55, 0.75)


def mannequin_triangles(path, part):
    """The MANNEQUIN mesh of the reference body, moved so that the part's anchor is the origin."""
    doc, buffers = ac.load_gltf(path)
    ax = ac.ANCHORS[part]
    tris = []
    for node in doc.get("nodes", []):
        if "mesh" not in node or not node.get("name", "").startswith("MANNEQUIN"):
            continue
        m = ac.node_matrix(node)
        for prim in doc["meshes"][node["mesh"]]["primitives"]:
            pos = ac.read_accessor(doc, buffers, prim["attributes"]["POSITION"])
            idx = [i[0] for i in ac.read_accessor(doc, buffers, prim["indices"])] if "indices" in prim else list(range(len(pos)))
            wp = [tuple(m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r] - ax[r] for r in range(3)) for p in pos]
            for i in range(0, len(idx) - 2, 3):
                tris.append(((wp[idx[i]], wp[idx[i + 1]], wp[idx[i + 2]]), None))
    return tris


def piece_triangles(model, texture):
    tris, _ = ac.gltf_triangles(model)
    try:
        w, h, pixels, _ = ac.read_png(texture)
    except Exception:
        w, h, pixels = 1, 1, [(200, 120, 60)]
    out = []
    for t in tris:
        u = sum(v[2][0] for v in t) / 3.0
        v = sum(v[2][1] for v in t) / 3.0
        x = int((u % 1.0) * w) % w
        y = int((v % 1.0) * h) % h
        out.append((tuple(v[0] for v in t), pixels[y * w + x]))
    return out


def shade(a, b, c, col):
    u = [b[k] - a[k] for k in range(3)]
    w = [c[k] - a[k] for k in range(3)]
    n = (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])
    ln = (n[0] ** 2 + n[1] ** 2 + n[2] ** 2) ** 0.5 or 1.0
    d = abs(n[0] * LIGHT[0] + n[1] * LIGHT[1] + n[2] * LIGHT[2]) / ln   # both sides lit (the game draws both)
    f = 0.45 + 0.55 * d
    return tuple(min(255, int(ch * f)) for ch in col)


def raster(img, zbuf, W, ox, tris, project, scale, cx, cy, colour_default):
    for (a, b, c), col in tris:
        pts = []
        for p in (a, b, c):
            sx, sy, depth = project(p)
            pts.append((ox + VIEW / 2 + (sx - cx) * scale, TOP + VIEW / 2 - (sy - cy) * scale, depth))
        x0 = max(ox, int(min(p[0] for p in pts)))
        x1 = min(ox + VIEW - 1, int(max(p[0] for p in pts)) + 1)
        y0 = max(TOP, int(min(p[1] for p in pts)))
        y1 = min(TOP + VIEW - 1, int(max(p[1] for p in pts)) + 1)
        if x0 > x1 or y0 > y1:
            continue
        (ax_, ay, az), (bx, by, bz), (qx, qy, qz) = pts
        area = (bx - ax_) * (qy - ay) - (by - ay) * (qx - ax_)
        if abs(area) < 1e-9:
            continue
        rgb = bytes(shade(a, b, c, col or colour_default))
        for y in range(y0, y1 + 1):
            py = y + 0.5
            for x in range(x0, x1 + 1):
                px = x + 0.5
                w0 = ((bx - px) * (qy - py) - (by - py) * (qx - px)) / area
                w1 = ((qx - px) * (ay - py) - (qy - py) * (ax_ - px)) / area
                w2 = 1.0 - w0 - w1
                if w0 < 0 or w1 < 0 or w2 < 0:
                    continue
                z = w0 * az + w1 * bz + w2 * qz
                o = y * W + x
                if z > zbuf[o]:
                    zbuf[o] = z
                    img[o * 3:o * 3 + 3] = rgb


def rect(img, W, x0, y0, x1, y1, col, ox):
    x0, x1 = int(max(ox, min(x0, x1))), int(min(ox + VIEW - 1, max(x0, x1)))
    y0, y1 = int(max(TOP, min(y0, y1))), int(min(TOP + VIEW - 1, max(y0, y1)))
    for t in range(2):
        for x in range(x0, x1 + 1):
            for y in (y0 + t, y1 - t):
                img[(y * W + x) * 3:(y * W + x) * 3 + 3] = bytes(col)
        for y in range(y0, y1 + 1):
            for x in (x0 + t, x1 - t):
                img[(y * W + x) * 3:(y * W + x) * 3 + 3] = bytes(col)


def render(model, texture, part, mannequin, out_png, title):
    piece = piece_triangles(model, texture)
    body = []
    if mannequin and os.path.isfile(mannequin):
        try:
            body = mannequin_triangles(mannequin, part)
        except Exception:
            body = []
    pts = [p for t, _ in piece for p in t]
    lo = [min(p[k] for p in pts) for k in range(3)]
    hi = [max(p[k] for p in pts) for k in range(3)]
    zmin, zmax = ac.ZONES[part]
    inside = all(zmin[k] - 1e-6 <= lo[k] and hi[k] <= zmax[k] + 1e-6 for k in range(3))
    # what each view must show: the zone and the piece, with a margin
    flo = [min(lo[k], zmin[k]) for k in range(3)]
    fhi = [max(hi[k], zmax[k]) for k in range(3)]
    span = max(fhi[0] - flo[0], fhi[1] - flo[1], fhi[2] - flo[2]) * 1.35
    scale = VIEW / span
    W, H = VIEW * 2 + 10, TOP + VIEW + 30
    img = bytearray(b"\xf4" * (W * H * 3))
    # the side view looks from the character's right (its front to the right of the picture), but a left wrist piece
    # is seen from the character's left (else the body hides it)
    if part == "wrist_left":
        side = lambda p: (-p[2], p[1], p[0])
    else:
        side = lambda p: (p[2], p[1], -p[0])
    views = (("FRENTE", lambda p: (p[0], p[1], p[2]), 0), ("COSTADO", side, VIEW + 10))
    corners = [(x, y, z) for x in (zmin[0], zmax[0]) for y in (zmin[1], zmax[1]) for z in (zmin[2], zmax[2])]
    fcorners = [(x, y, z) for x in (flo[0], fhi[0]) for y in (flo[1], fhi[1]) for z in (flo[2], fhi[2])]
    frame = (40, 160, 40) if inside else (210, 30, 30)
    for label, project, ox in views:
        fp = [project(c) for c in fcorners]
        cx = (min(p[0] for p in fp) + max(p[0] for p in fp)) / 2
        cy = (min(p[1] for p in fp) + max(p[1] for p in fp)) / 2
        zp = [project(c) for c in corners]
        for y in range(TOP, TOP + VIEW):
            o = (y * W + ox) * 3
            img[o:o + VIEW * 3] = b"\xff" * (VIEW * 3)
        zbuf = [-1e9] * (W * H)
        raster(img, zbuf, W, ox, body, project, scale, cx, cy, (175, 175, 182))
        raster(img, zbuf, W, ox, piece, project, scale, cx, cy, (200, 120, 60))
        sx = lambda v: ox + VIEW / 2 + (v - cx) * scale
        sy = lambda v: TOP + VIEW / 2 - (v - cy) * scale
        rect(img, W, sx(min(p[0] for p in zp)), sy(min(p[1] for p in zp)), sx(max(p[0] for p in zp)),
             sy(max(p[1] for p in zp)), frame, ox)
        x, y = int(sx(0)), int(sy(0))
        for d in range(-6, 7):
            for t in (-1, 0, 1):
                for px, py in ((x + d, y + t), (x + t, y + d)):
                    if ox <= px < ox + VIEW and TOP <= py < TOP + VIEW:
                        img[(py * W + px) * 3:(py * W + px) * 3 + 3] = b"\xe6\xb4\x00"
        draw_text(img, W, ox + 6, TOP + VIEW + 8, label, 2, (60, 60, 60))
    draw_text(img, W, 6, 8, title[:52], 2, (0, 0, 0))
    draw_text(img, W, 6, 24, ("ZONA OK" if inside else "SE SALE DE LA ZONA (MARCO ROJO)"), 2, frame)
    write_png(out_png, W, H, img)
    return out_png


if __name__ == "__main__":
    if len(sys.argv) < 5:
        print(__doc__)
        sys.exit(2)
    render(sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4] if len(sys.argv) > 5 else None, sys.argv[-1], "VISTA")
