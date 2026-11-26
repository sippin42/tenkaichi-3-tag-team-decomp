#!/usr/bin/env python3
"""Accessories, part 296: the result of `acc_convert.py --check` said in SPANISH, in plain words a modder can act on
("Se pasa 3 cm por arriba de la zona de la cabeza: achicala o bajala").

It is a layer on top of acc_convert.py: it reads the codes and numbers acc_convert gives with its messages (Msg,
PieceError.code / .info, the "facts" of a check) and never changes what acc_convert computes or writes (the .bt3acc
is the same byte for byte). Used by `acc_convert.py --lang es` and by the modders' COMPROBAR tool
(tools/modder_package). Standard library only.

    analyse(json_path) -> {"verdict": "ok" | "warn" | "no", "errors": [...], "warnings": [...], "facts": {...} | None}

The verdict follows acc_convert's (errors = not accepted; warnings = accepted with warnings), plus two cases this
layer refuses on its own because the piece would be in the wrong place in the game (acc_convert only warns there):
the piece looks exported with the wrong axes (it would fit its zone once turned the "+Y Up" way), or it looks
modelled on the whole mannequin instead of on the part's template (it would fit once moved by the part's anchor),
or it does not touch its part's zone at all.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import acc_convert as ac  # noqa: E402

PART_ES = {
    "head": "la cabeza", "face": "la cara", "neck": "el cuello", "back": "la espalda",
    "wrist_left": "la muñeca izquierda", "wrist_right": "la muñeca derecha", "waist": "la cintura",
}
# The modders' folders (tools/modder_package): folder name -> part
FOLDERS = [
    ("cabeza", "head"), ("cara", "face"), ("cuello", "neck"), ("espalda", "back"),
    ("muneca_izquierda", "wrist_left"), ("muneca_derecha", "wrist_right"), ("cintura", "waist"),
]
FOLDER_OF = {p: f for f, p in FOLDERS}

# Per axis (0 X, 1 Y, 2 Z) and side (0 = the low side, 1 = the high side): where it sticks out, and what to do
SIDES = {
    (0, 0): ("por el lado derecho del personaje", "correla hacia su izquierda"),
    (0, 1): ("por el lado izquierdo del personaje", "correla hacia su derecha"),
    (1, 0): ("por abajo", "subila"),
    (1, 1): ("por arriba", "bajala"),
    (2, 0): ("por atrás", "llevala hacia adelante"),
    (2, 1): ("por adelante", "llevala hacia atrás"),
}
SIZE_WORD = ("de ancho", "de alto", "de profundidad")
# A piece that sticks out of its zone (but is in the right place): acc_convert accepts it with a warning, and so does
# this layer. True = refuse it ("NO ACEPTADA") in the modders' tool.
ZONE_OUTSIDE_REFUSES = False
TEMPLATE_WORDS = ("MANNEQUIN", "ZONE", "ANCHOR", "AXIS", "LABEL", "RULER", "LIMITS", "TITLE", "EYE LINE", "BELT",
                  # (part 296b) the Spanish templates' objects
                  "MANIQUÍ", "ZONA ", "BORDES DE LA ZONA", "ANCLA ", "EJE +", "ETIQUETA", "REGLA", "LÍMITES", "TÍTULO",
                  "LÍNEA DE LOS OJOS", "LÍNEA DEL CINTURÓN")


def cm(m):
    c = abs(m) * 100.0
    return "menos de 1 cm" if c < 0.5 else "%d cm" % round(c)


def zone_lines(part, lo, hi):
    """Spanish lines for a box (metres around the anchor) that sticks out of its part's zone; [] if it is inside."""
    zmin, zmax = ac.ZONES[part]
    out = []
    for k in range(3):
        below = zmin[k] - lo[k] > 1e-6
        above = hi[k] - zmax[k] > 1e-6
        if below and above:
            out.append("Es demasiado grande para %s: mide %s %s y la zona deja %s. Achicala."
                       % (PART_ES[part], cm(hi[k] - lo[k]), SIZE_WORD[k], cm(zmax[k] - zmin[k])))
        elif below or above:
            side = 1 if above else 0
            where, fix = SIDES[(k, side)]
            over = hi[k] - zmax[k] if above else zmin[k] - lo[k]
            out.append("Se pasa %s %s de la zona de %s: achicala o %s." % (cm(over), where, PART_ES[part], fix))
    return out


def inside(part, lo, hi):
    zmin, zmax = ac.ZONES[part]
    return all(zmin[k] - 1e-6 <= lo[k] and hi[k] <= zmax[k] + 1e-6 for k in range(3))


def placement_problem(part, lo, hi, own_fraction):
    """None, or a Spanish line when the piece is clearly in the wrong place (wrong axes, wrong origin, nowhere)."""
    if inside(part, lo, hi):
        return None
    # exported without "+Y Up": the file has Blender's own axes (Z up, front = -Y); turned back it would be
    # (x, z, -y)
    tlo = (lo[0], lo[2], -hi[1])
    thi = (hi[0], hi[2], -lo[1])
    if inside(part, tlo, thi):
        return ("Parece que los ejes están mal: la pieza sale acostada. Exportá de nuevo con la casilla "
                "'+Y hacia arriba' (+Y Up) marcada.")
    # modelled on the whole mannequin (feet on the floor) instead of on the part's template (anchor = origin)
    ax = ac.ANCHORS[part]
    slo = tuple(lo[k] - ax[k] for k in range(3))
    shi = tuple(hi[k] - ax[k] for k in range(3))
    if inside(part, slo, shi):
        return ("Parece que la hiciste sobre el maniquí completo y no sobre la plantilla de esta carpeta: quedó lejos "
                "del punto de agarre. Abrí la plantilla de la carpeta (PLANTILLA_%s_ES.glb), poné la pieza en su zona y "
                "exportá de nuevo." % FOLDER_OF[part])
    if own_fraction == 0:
        return ("La pieza no está en la zona de %s (ni la toca). ¿La pusiste en la carpeta correcta? ¿La hiciste sobre "
                "la plantilla de esta carpeta, sin mover el origen?" % PART_ES[part])
    return None


def error_es(code, info, text):
    """One acc_convert error (PieceError or an error Msg) in Spanish."""
    if code == "png_bad":
        return "La textura .png no se puede leer: abrila en un programa de dibujo y guardala de nuevo como PNG."
    if code == "png_interlaced":
        return "La textura .png está guardada 'entrelazada': guardala de nuevo como PNG sin entrelazado."
    if code == "gltf_bad":
        return ("El .glb no es un archivo glTF 2.0 que se pueda leer: exportalo de nuevo desde Blender "
                "(Archivo > Exportar > glTF 2.0).")
    if code == "gltf_compressed":
        return ("El .glb está comprimido: exportalo de nuevo con la casilla 'Comprimir malla con Draco' "
                "(Draco Mesh Compression) desmarcada.")
    if code == "gltf_bin_missing":
        return ("Lo exportaste como 'glTF Separado' (.gltf + .bin): exportá de nuevo eligiendo Formato "
                "'glTF Binario (.glb)'.")
    if code == "gltf_sparse":
        return "El .glb tiene un formato que no se acepta: exportalo de nuevo con las opciones del LEEME."
    if code == "zero_scale":
        return ("Un objeto tiene escala cero: en Blender, Objeto > Aplicar > Todas las transformaciones "
                "(Object > Apply > All Transforms) y exportá de nuevo.")
    if code == "no_uv":
        names = info.get("nodes", [])
        if any(n.upper().startswith(TEMPLATE_WORDS) for n in names):
            return ("Exportaste también la plantilla (el maniquí, las zonas...). Seleccioná SOLO tu pieza y exportá "
                    "con la casilla 'Objetos seleccionados' (Selected Objects) marcada.")
        return ("La pieza no tiene mapa UV (dónde va la textura): en Blender, en Modo Edición, seleccioná todo (tecla A) "
                "y UV > Proyección UV inteligente (UV > Smart UV Project); después exportá de nuevo.")
    if code == "no_triangles":
        return ("El .glb está vacío: no tiene ninguna malla. Seleccioná tu pieza antes de exportar (con 'Objetos "
                "seleccionados' marcado).")
    if code == "zero_area":
        return "Todos los triángulos de la pieza están aplastados (no tienen superficie): revisá la malla."
    if code == "tex_side":
        return ("La textura mide %d x %d píxeles y cada lado tiene que ser potencia de 2: 8, 16, 32, 64, 128 o 256. "
                "Cambiale el tamaño (lo mejor: 128 x 128)." % (info["w"], info["h"]))
    if code == "strip_vertices":
        return ("Tiene demasiado detalle: %d triángulos, que ocupan %d de los %d puntos permitidos. Sacale triángulos "
                "(en Blender: modificador Diezmar / Decimate) o hacé menos cortes en el mapa UV."
                % (info["triangles"], info["n"], info["limit"]))
    if code == "chain_bytes":
        return ("Tiene demasiado detalle: %d triángulos, que ocupan %d de los %d bytes permitidos. Sacale triángulos "
                "(en Blender: modificador Diezmar / Decimate)." % (info["triangles"], info["n"], info["limit"]))
    return "Error: %s" % text


def warning_es(code, info, text):
    """One acc_convert warning in Spanish (None = said elsewhere: the zone)."""
    if code == "zone_outside":
        return None
    if code == "skin":
        return "Tiene huesos (armadura): se ignoran, la pieza es rígida."
    if code == "animations":
        return "Tiene animaciones: se ignoran."
    if code == "prim_mode":
        return "Tiene líneas o puntos sueltos: se ignoran."
    if code == "materials":
        return "Tiene %d materiales: todos usan la misma textura .png. Mejor usá uno solo." % info["n"]
    if code == "uv_outside":
        return "Parte del mapa UV se sale del cuadrado de la textura: ahí la textura se repite."
    if code == "tex_big":
        return "La textura es de %d x %d: se acepta, pero lo recomendado es 128 x 128." % (info["w"], info["h"])
    if code == "transparent":
        return "La textura tiene partes transparentes: en el juego la pieza se ve entera (sin transparencia)."
    if code == "colours":
        return "La textura tiene %d colores: se reduce a 256 (puede verse apenas distinta)." % info["n"]
    return "Aviso: %s" % text


def looks_flat(model):
    """True when most corners have their own normal (Blender's flat shading, the default of its new objects): every
    such corner is one more vertex for the game (measured in Blender 5.3: a torus of 384 triangles is 1088 strip
    vertices flat and 472 smooth)."""
    try:
        tris, _ = ac.gltf_triangles(model)
        verts, _ = ac.weld(ac.to_game(tris))
    except Exception:
        return False
    positions = {tuple(round(x, 5) for x in v[0]) for v in verts}
    return len(verts) > 1.6 * max(1, len(positions))


def analyse(json_path):
    """Checks a piece (acc_convert.convert(check=True), its English output hidden) and says it in Spanish."""
    import io
    import contextlib
    buf = io.StringIO()
    try:
        with contextlib.redirect_stdout(buf):
            r = ac.convert(json_path, check=True)
    except ac.PieceError as e:
        return {"verdict": "no", "errors": [error_es(e.code, e.info, str(e))], "warnings": [], "facts": None}
    f = r["facts"]
    part = f["part"]
    codes = [getattr(m, "code", "") for m in r["errors"]]
    errors = [error_es(getattr(m, "code", ""), getattr(m, "info", {}), m) for m in r["errors"]
              if not (getattr(m, "code", "") == "chain_bytes" and "strip_vertices" in codes)]
    warnings = [w for w in (warning_es(getattr(m, "code", ""), getattr(m, "info", {}), m) for m in r["warnings"]) if w]
    lo, hi = f["lo_m"], f["hi_m"]
    own = next((fr for fr, n in r["zones"]["inside"] if n == part), 0)
    bad_place = placement_problem(part, lo, hi, own)
    if bad_place:
        errors.append(bad_place)
    elif ZONE_OUTSIDE_REFUSES:
        errors += zone_lines(part, lo, hi)
    else:
        warnings = zone_lines(part, lo, hi) + warnings
    if ("strip_vertices" in codes or "chain_bytes" in codes) and looks_flat(f["model"]):
        errors.insert(0, "Tiene el sombreado plano (facetado) y eso la hace muy pesada: en Blender, clic derecho sobre "
                         "la pieza > Sombrear suave (Shade Smooth), y exportá de nuevo. Con eso solo suele alcanzar.")
    errors = list(dict.fromkeys(errors))      # the texture's two sides give the same line
    verdict = "no" if errors else ("warn" if warnings else "ok")
    return {"verdict": verdict, "errors": errors, "warnings": warnings, "facts": f}


def summary_line(f):
    """The piece's numbers in one short Spanish line."""
    return ("%d triángulos (%d de %d puntos), textura %d x %d, mide %s x %s x %s (ancho x alto x profundidad)"
            % (f["triangles"], f["strip_vertices"], ac.MAX_STRIP_VERTICES, f["w"], f["h"],
               cm(f["hi_m"][0] - f["lo_m"][0]), cm(f["hi_m"][1] - f["lo_m"][1]), cm(f["hi_m"][2] - f["lo_m"][2])))


def main_es(json_path, out=None, check=False):
    """`acc_convert.py --lang es [--check] pieza.json`."""
    r = analyse(json_path)
    print("PIEZA %s" % json_path)
    if r["facts"]:
        print("  " + summary_line(r["facts"]))
    for e in r["errors"]:
        print("  NO: " + e)
    for w in r["warnings"]:
        print("  OJO: " + w)
    if r["verdict"] == "no":
        print("RESULTADO: NO ACEPTADA (arreglá lo de arriba)")
        return 1
    if check:
        print("RESULTADO: ACEPTADA" + (" (con avisos)" if r["verdict"] == "warn" else ""))
        return 0
    import io
    import contextlib
    with contextlib.redirect_stdout(io.StringIO()):
        rep = ac.convert(json_path, out)
    print("RESULTADO: ACEPTADA; escrita %s (%d bytes)" % (rep["out"], rep["bytes"]))
    return 0


if __name__ == "__main__":
    sys.exit(ac.main(["--lang", "es"] + sys.argv[1:]))
