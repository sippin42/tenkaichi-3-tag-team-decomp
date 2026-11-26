"""Accessories, part 296: checks of the modders' package against the REAL Blender (run in the background, no window).

    blender -b --factory-startup --python-exit-code 1 -P tools/modder_package/blender_check.py -- tools/modder_template tools/modder_template/mannequin_reference.glb <out folder>

(a) every template_<part>.glb and template_<part>_es.glb (part 296b, Spanish texts) imports with its zone, anchor and
    axes where GUIDE_ES / the LEEME say (Blender's own axes: glTF (x, y, z) -> Blender (x, -z, y); front = Blender -Y,
    up = +Z, the character's left = +X), and the Spanish one is the same scene but for its letters;
(b) pieces made from nothing on each template and exported with EXACTLY the LEEME's options -> <out>/buenas/<folder>
(c) the usual mistakes (too tall, wrong axes, no texture, 100 x 100 texture, too many triangles, the template exported
    too, glTF Separate, modelled on the whole mannequin, flat shading) -> <out>/malas/<folder>
Then copy <out>/buenas and <out>/malas into the package's folders and double click COMPROBAR.bat.
Measured with Blender 5.3.0 (part 296)."""
import bpy
import math
import os
import sys

argv = sys.argv[sys.argv.index("--") + 1:]
TPL, MANNEQUIN, OUT = argv
print("BLENDER", bpy.app.version_string)

ZONES = {
    "head": ((-0.25, -0.05, -0.25), (0.25, 0.55, 0.25)),
    "face": ((-0.20, -0.12, 0.00), (0.20, 0.20, 0.30)),
    "neck": ((-0.16, -0.12, -0.16), (0.16, 0.10, 0.20)),
    "back": ((-0.30, -0.45, -0.60), (0.30, 0.40, -0.10)),
    "wrist_left": ((-0.15, -0.10, -0.10), (0.05, 0.10, 0.10)),
    "wrist_right": ((-0.05, -0.10, -0.10), (0.15, 0.10, 0.10)),
    "waist": ((-0.30, -0.20, -0.25), (0.30, 0.30, 0.25)),
}
FOLDER = {"head": "cabeza", "face": "cara", "neck": "cuello", "back": "espalda", "wrist_left": "muneca_izquierda",
          "wrist_right": "muneca_derecha", "waist": "cintura"}


def clear():
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete()
    for coll in (bpy.data.meshes, bpy.data.materials, bpy.data.images):
        for x in list(coll):
            coll.remove(x)


def world_box(obj):
    from mathutils import Vector
    pts = [obj.matrix_world @ Vector(c) for c in obj.bound_box]
    return [min(p[k] for p in pts) for k in range(3)], [max(p[k] for p in pts) for k in range(3)]


def close(a, b, tol=0.003):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


# ------------------------------------------------------------------ (a) the templates import as the guide says
# (part 296b) both languages: template_<part>.glb (English) and template_<part>_es.glb (Spanish), and the Spanish one
# must be the same scene: same objects, same boxes for everything but the flat letters, names not cut by Blender.
PREFIX = {
    "en": {"zone": "ZONE ", "edges": "ZONE EDGES", "anchor": "ANCHOR", "front": "AXIS +Z", "up": "AXIS +Y",
           "left": "AXIS +X", "man": "MANNEQUIN", "text": ("LABEL", "LIMITS", "TITLE", "RULER labels")},
    "es": {"zone": "ZONA ", "edges": "BORDES DE LA ZONA", "anchor": "ANCLA", "front": "EJE +Z", "up": "EJE +Y",
           "left": "EJE +X", "man": "MANIQUÍ", "text": ("ETIQUETA", "LÍMITES", "TÍTULO", "REGLA números")},
}


def glb_node_names(path):
    import json
    import struct
    data = open(path, "rb").read()
    n = struct.unpack_from("<I", data, 12)[0]
    return [nd.get("name", "") for nd in json.loads(data[20:20 + n].decode("utf-8"))["nodes"]]


a_ok = True
shapes = {}
for lang, suffix in (("en", ""), ("es", "_es")):
    P = PREFIX[lang]
    for part, (zmin, zmax) in ZONES.items():
        clear()
        path = os.path.join(TPL, "template_%s%s.glb" % (part, suffix))
        bpy.ops.import_scene.gltf(filepath=path)
        objs = {o.name: o for o in bpy.context.scene.objects}
        zone = next(o for n, o in objs.items() if n.startswith(P["zone"]) and not n.startswith(P["edges"]))
        lo, hi = world_box(zone)
        # glTF (x, y, z) -> Blender (x, -z, y)
        exp_lo = (zmin[0], -zmax[2], zmin[1])
        exp_hi = (zmax[0], -zmin[2], zmax[1])
        anchor = next(o for n, o in objs.items() if n.startswith(P["anchor"]))
        alo, ahi = world_box(anchor)
        acen = [(alo[k] + ahi[k]) / 2 for k in range(3)]
        flo, fhi = world_box(next(o for n, o in objs.items() if n.startswith(P["front"])))
        ulo, uhi = world_box(next(o for n, o in objs.items() if n.startswith(P["up"])))
        llo, lhi = world_box(next(o for n, o in objs.items() if n.startswith(P["left"])))
        mlo, mhi = world_box(next(o for n, o in objs.items() if n.startswith(P["man"])))
        names = glb_node_names(path)
        checks = {
            "zone box = guide (Blender X, -Z, Y)": close(lo, exp_lo) and close(hi, exp_hi),
            "anchor at the origin": close(acen, (0, 0, 0), 0.01),
            "front axis toward Blender -Y": flo[1] < -0.05 and fhi[1] < 0.02,
            "up axis toward Blender +Z": uhi[2] > 0.05 and ulo[2] > -0.02,
            "left axis toward Blender +X": lhi[0] > 0.05 and llo[0] > -0.02,
            "scale 1 (no import scaling)": all(abs(s - 1) < 1e-6 for o in objs.values() for s in o.scale),
            "every object name as in the file": sorted(objs) == sorted(names),
        }
        # every non-text object's box, in file order (the two languages have the same order)
        boxes = []
        for nm in names:
            if not nm.startswith(P["text"]):
                b = world_box(objs[nm])
                boxes.append(tuple(round(x, 5) for x in b[0] + b[1]))
        shapes[(lang, part)] = (len(objs), boxes, [round(x, 5) for x in lo + hi], [round(x, 5) for x in acen])
        print("TEMPLATE %s %-11s objects=%d zone=%s..%s anchor=%s mannequin=%s..%s" % (
            lang, part, len(objs), [round(x, 3) for x in lo], [round(x, 3) for x in hi], [round(x, 3) for x in acen],
            [round(x, 2) for x in mlo], [round(x, 2) for x in mhi]))
        for k, v in checks.items():
            print("   %-40s %s" % (k, "OK" if v else "FAIL"))
            a_ok &= v
for part in ZONES:
    e, s_ = shapes[("en", part)], shapes[("es", part)]
    same = e[0] == s_[0] and e[1] == s_[1] and e[2] == s_[2] and e[3] == s_[3]
    print("ES = EN %-11s objects %d / %d, non-text boxes %d / %d identical, zone and anchor identical: %s"
          % (part, e[0], s_[0], len(e[1]), len(s_[1]), "OK" if same else "FAIL"))
    a_ok &= same
print("TEMPLATES ALL OK" if a_ok else "TEMPLATES FAIL")


# ------------------------------------------------------------------ (b), (c) pieces made in Blender and exported
def texture(name, w, h, path):
    img = bpy.data.images.new(name, w, h)
    px = []
    for y in range(h):
        for x in range(w):
            c = (0.9, 0.2, 0.1) if ((x * 8 // w) + (y * 8 // h)) % 2 else (0.95, 0.85, 0.2)
            px += [c[0], c[1], c[2], 1.0]
    img.pixels = px
    if path:
        img.filepath_raw = path
        img.file_format = "PNG"
        img.save()
    return img


def material_with(img):
    mat = bpy.data.materials.new("mat")
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = img
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    return mat


def make_piece(part, kind="good"):
    """A simple piece of each part, the way a beginner would (primitives, moved / rotated / scaled, not applied)."""
    if part == "head":
        if kind == "tall":
            bpy.ops.mesh.primitive_cone_add(vertices=24, radius1=0.15, depth=0.8, location=(0, 0, 0.45))
        elif kind == "dense":
            bpy.ops.mesh.primitive_uv_sphere_add(segments=64, ring_count=32, radius=0.15, location=(0, 0, 0.25))
        elif kind == "fullbody":
            bpy.ops.mesh.primitive_cone_add(vertices=24, radius1=0.15, depth=0.2, location=(0, -0.014, 1.625 + 0.3))
        else:
            bpy.ops.mesh.primitive_cone_add(vertices=24, radius1=0.15, depth=0.2, location=(0, 0, 0.3))
    elif part == "face":
        bpy.ops.mesh.primitive_cube_add(size=1, location=(0, -0.15, 0.0))
        bpy.context.object.scale = (0.3, 0.02, 0.06)
    elif part == "neck":
        bpy.ops.mesh.primitive_torus_add(major_radius=0.1, minor_radius=0.02, major_segments=24, minor_segments=8)
    elif part == "back":
        bpy.ops.mesh.primitive_cube_add(size=1, location=(0, 0.35, 0.0), rotation=(0, 0, math.radians(10)))
        bpy.context.object.scale = (0.3, 0.15, 0.4)
    elif part in ("wrist_left", "wrist_right"):
        x = -0.03 if part == "wrist_left" else 0.03
        bpy.ops.mesh.primitive_torus_add(major_radius=0.06, minor_radius=0.015, major_segments=24, minor_segments=8,
                                         location=(x, 0, 0), rotation=(0, math.radians(90), 0))
    elif part == "waist":
        bpy.ops.mesh.primitive_torus_add(major_radius=0.2, minor_radius=0.03, major_segments=32, minor_segments=8,
                                         location=(0, 0, 0.15))
    obj = bpy.context.object
    if part in ("head", "neck", "wrist_left", "wrist_right", "waist") and kind != "flat":
        bpy.ops.object.shade_smooth()        # the LEEME's step 2 for round pieces: Sombrear suave (Shade Smooth)
    if kind == "modifier":
        m = obj.modifiers.new("bevel", "BEVEL")
        m.width = 0.005
    return obj


def export(path, **over):
    """EXACTLY the options of the LEEME: Formato glTF Binario (.glb), Incluir > Limitar a > Objetos seleccionados,
    Transformación > +Y hacia arriba (already on), Datos > Malla > Aplicar modificadores; the rest as it comes."""
    opts = dict(filepath=path, export_format="GLB", use_selection=True, export_yup=True, export_apply=True)
    opts.update(over)
    bpy.ops.export_scene.gltf(**opts)


def case(folder_out, part, name, kind="good", tex=(128, 128), save_png=True, template=True, suffix="", **exp):
    clear()
    if template:
        if kind == "fullbody":
            bpy.ops.import_scene.gltf(filepath=MANNEQUIN)
        else:
            bpy.ops.import_scene.gltf(filepath=os.path.join(TPL, "template_%s%s.glb" % (part, suffix)))
    bpy.ops.object.select_all(action="DESELECT")
    obj = make_piece(part, kind)
    obj.name = name
    d = os.path.join(OUT, folder_out, FOLDER[part])
    os.makedirs(d, exist_ok=True)
    png = os.path.join(d, name + ".png") if save_png else None
    img = texture(name, tex[0], tex[1], png)
    obj.data.materials.append(material_with(img))
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    ext = ".gltf" if exp.get("export_format") == "GLTF_SEPARATE" else ".glb"
    export(os.path.join(d, name + ext), **exp)
    print("EXPORTED", folder_out, part, name, kind, exp)


for part in ZONES:
    case("buenas", part, {"head": "gorro", "face": "visor", "neck": "collar", "back": "mochila",
                          "wrist_left": "pulsera_izq", "wrist_right": "pulsera_der", "waist": "cinturon"}[part])
case("buenas", "head", "gorro_con_bisel", kind="modifier")
case("buenas", "face", "visor_plantilla_es", suffix="_es")          # (part 296b) made on the Spanish template
case("malas", "head", "gorro_alto", kind="tall")
case("malas", "head", "gorro_ejes_mal", export_yup=False)
case("malas", "face", "visor_sin_textura", save_png=False)
case("malas", "neck", "collar_textura_100", tex=(100, 100))
case("malas", "head", "bola_con_detalle", kind="dense")
case("malas", "back", "mochila_con_plantilla", use_selection=False)
case("malas", "back", "mochila_con_plantilla_es", use_selection=False, suffix="_es")
case("malas", "waist", "cinturon_separado", export_format="GLTF_SEPARATE")
case("malas", "head", "gorro_maniqui_entero", kind="fullbody")
case("malas", "neck", "collar_plano", kind="flat")
case("malas", "head", "gorro_textura_jpg", save_png=False)
print("BLENDER TESTS DONE")
