#!/usr/bin/env python3
"""Accessories, part 296: the modders' COMPROBAR tool (run by COMPROBAR.bat with the Python that comes in the folder).

The modder only puts <pieza>.glb + <pieza>.png in the folder of the body part (cabeza, cara, cuello, espalda,
muneca_izquierda, muneca_derecha, cintura). This script, for every piece of every folder:
  - writes the piece's JSON itself (part = the folder; name = <pieza>.txt if there is one, else the file's name;
    author = the one line of autor.txt in the main folder, else "sin autor");
  - checks it with acc_convert.py (the same check the game's converter does) and says the result in Spanish, in
    plain words (acc_es.py);
  - draws a preview picture in VISTAS PREVIAS (vista_previa.py);
  - copies the accepted ones (.glb, .png, .json) to LISTAS PARA ENVIAR, and zips that folder.
It never changes the modder's own files. LISTAS PARA ENVIAR and VISTAS PREVIAS are made again on every run.

    comprobar.py [main folder]      (default: the folder above this script's folder)
"""
import json
import os
import shutil
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
if not os.path.isfile(os.path.join(HERE, "acc_convert.py")):      # run from the repository: tools/modder_package
    sys.path.insert(1, os.path.dirname(HERE))
import acc_convert as ac  # noqa: E402
import acc_es  # noqa: E402

READY = "LISTAS PARA ENVIAR"
PREVIEWS = "VISTAS PREVIAS"
TEMPLATE_PREFIX = "plantilla"        # PLANTILLA_<carpeta>_ES.glb / _EN.glb (part 296b): never a piece
MANNEQUIN = os.path.join("plantillas", "maniqui_completo.glb")
IGNORED_EXT = (".blend", ".blend1", ".blend2", ".txt", ".bin", ".ini", ".db", ".md", ".bt3acc", ".json")


def say(text=""):
    print(text)


def fit_bytes(text, limit):
    """The longest start of `text` whose UTF-8 is at most `limit` bytes (the .bt3acc's name / author fields)."""
    b = text.encode("utf-8")
    if len(b) <= limit:
        return text
    return b[:limit].decode("utf-8", "ignore").rstrip()


def read_line(path):
    for enc in ("utf-8-sig", "cp1252"):
        try:
            with open(path, "r", encoding=enc) as f:
                for line in f:
                    line = line.strip()
                    if line:
                        return line
            return ""
        except UnicodeDecodeError:
            continue
    return ""


def nice_name(stem):
    s = stem.replace("_", " ").replace("-", " ").strip()
    s = " ".join(s.split())
    return (s[:1].upper() + s[1:]) if s else stem


def clean_output(root):
    """Empties LISTAS PARA ENVIAR and VISTAS PREVIAS of what this tool puts there (nothing else is deleted)."""
    for folder, exts in ((READY, (".glb", ".png", ".json")), (PREVIEWS, (".png",))):
        d = os.path.join(root, folder)
        os.makedirs(d, exist_ok=True)
        for f in os.listdir(d):
            if f.lower().endswith(exts) and os.path.isfile(os.path.join(d, f)):
                os.remove(os.path.join(d, f))
    z = os.path.join(root, READY + ".zip")
    if os.path.isfile(z):
        os.remove(z)


def pieces_of(folder_path):
    """[(stem, glb or None, png or None, problem or None)], and the loose textures without a model."""
    files = sorted(f for f in os.listdir(folder_path) if os.path.isfile(os.path.join(folder_path, f)))
    by_stem = {}
    for f in files:
        stem, ext = os.path.splitext(f)
        ext = ext.lower()
        if stem.lower().startswith(TEMPLATE_PREFIX) or ext in IGNORED_EXT or f.startswith("."):
            continue
        by_stem.setdefault(stem.lower(), {"stem": stem})[ext] = f
    out = []
    loose_png = [d for d in by_stem.values() if ".png" in d and ".glb" not in d and ".gltf" not in d]
    for key in sorted(by_stem):
        d = by_stem[key]
        stem = d["stem"]
        if ".glb" not in d and ".gltf" in d:
            out.append((stem, None, None, "Lo exportaste como 'glTF Separado' (.gltf): exportá de nuevo eligiendo "
                                          "Formato 'glTF Binario (.glb)'."))
            continue
        if ".glb" not in d:
            if ".png" in d:
                continue                        # a loose texture: said below
            other = [e for e in d if e != "stem"]
            out.append((stem, None, None, "El archivo %s no es ni un .glb ni un .png: no lo tengo en cuenta."
                        % d[other[0]]))
            continue
        glb = os.path.join(folder_path, d[".glb"])
        if ".png" in d:
            out.append((stem, glb, os.path.join(folder_path, d[".png"]), None))
        elif any(e in d for e in (".jpg", ".jpeg", ".webp", ".bmp", ".tga", ".gif")):
            out.append((stem, glb, None, "La textura tiene que ser .png: guardala como PNG con el nombre %s.png."
                        % stem))
        elif len(loose_png) == 1:
            out.append((stem, glb, None, "Falta %s.png. Hay una textura '%s': si es la de esta pieza, cambiale el "
                                         "nombre a %s.png (tiene que llamarse igual que el .glb)."
                        % (stem, loose_png[0][".png"], stem)))
        else:
            out.append((stem, glb, None, "Falta la textura %s.png (una imagen PNG con el mismo nombre que el .glb)."
                        % stem))
    matched = {s.lower() for s, g, p, e in out}
    loose = [d[".png"] for d in loose_png if d["stem"].lower() not in matched]
    return out, loose


def main(argv):
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    root = os.path.abspath(argv[0]) if argv else os.path.dirname(HERE)
    author_file = os.path.join(root, "autor.txt")
    author = read_line(author_file) if os.path.isfile(author_file) else ""
    author = fit_bytes(author, 15) or "sin autor"
    mannequin = os.path.join(root, MANNEQUIN)

    say("=" * 78)
    say("  COMPROBAR ACCESORIOS  -  autor: %s" % author)
    say("=" * 78)
    clean_output(root)
    ready_dir = os.path.join(root, READY)
    prev_dir = os.path.join(root, PREVIEWS)
    ok_list, warn_list, bad_list = [], [], []
    seen = {}
    tmp = tempfile.mkdtemp(prefix="bt3acc_")
    try:
        for folder, part in acc_es.FOLDERS:
            fpath = os.path.join(root, folder)
            if not os.path.isdir(fpath):
                continue
            pieces, loose = pieces_of(fpath)
            for stem, glb, png, problem in pieces:
                label = "%s/%s" % (folder, stem)
                say("")
                say("--- %s" % label)
                if problem is None and stem.lower() in seen:
                    problem = ("Ya hay otra pieza que se llama '%s' (en %s): cambiale el nombre a una de las dos."
                               % (stem, seen[stem.lower()]))
                if problem:
                    say("  NO: " + problem)
                    say("  >> NO ACEPTADA: arreglá lo de arriba y volvé a hacer doble clic en COMPROBAR.")
                    bad_list.append(label)
                    continue
                seen[stem.lower()] = folder
                name_file = os.path.join(fpath, stem + ".txt")
                name = read_line(name_file) if os.path.isfile(name_file) else ""
                name = fit_bytes(name or nice_name(stem), 31)
                meta = {"version": 1, "name": name, "author": author, "part": part,
                        "model": os.path.basename(glb), "texture": os.path.basename(png)}
                check_json = os.path.join(tmp, "pieza.json")
                with open(check_json, "w", encoding="utf-8") as f:
                    json.dump(dict(meta, model=glb, texture=png), f, ensure_ascii=False)
                r = acc_es.analyse(check_json)
                if r["facts"]:
                    say("  " + acc_es.summary_line(r["facts"]))
                for e in r["errors"]:
                    say("  NO: " + e)
                for w in r["warnings"]:
                    say("  OJO: " + w)
                if r["facts"]:
                    try:
                        import vista_previa
                        pic = os.path.join(prev_dir, "%s_%s.png" % (folder, stem))
                        vista_previa.render(glb, png, part, mannequin, pic, "%s  %s" % (folder, name))
                        say("  Vista previa: %s\\%s_%s.png" % (PREVIEWS, folder, stem))
                    except Exception:
                        pass
                if r["verdict"] == "no":
                    say("  >> NO ACEPTADA: arreglá lo de arriba y volvé a hacer doble clic en COMPROBAR.")
                    bad_list.append(label)
                    continue
                shutil.copyfile(glb, os.path.join(ready_dir, stem + ".glb"))
                shutil.copyfile(png, os.path.join(ready_dir, stem + ".png"))
                with open(os.path.join(ready_dir, stem + ".json"), "w", encoding="utf-8", newline="\n") as f:
                    json.dump({"version": 1, "name": name, "author": author, "part": part,
                               "model": stem + ".glb", "texture": stem + ".png"}, f, ensure_ascii=False, indent=2)
                    f.write("\n")
                if r["verdict"] == "warn":
                    say("  >> ACEPTADA, PERO MIRÁ LOS 'OJO' DE ARRIBA (se puede mandar así).")
                    warn_list.append(label)
                else:
                    say("  >> OK: ACEPTADA")
                    ok_list.append(label)
            for f in loose:
                say("")
                say("--- %s/%s" % (folder, f))
                say("  OJO: es una textura sin su .glb (falta %s.glb): no la tengo en cuenta."
                    % os.path.splitext(f)[0])
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    ready = ok_list + warn_list
    if ready:
        zpath = os.path.join(root, READY + ".zip")
        with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
            for f in sorted(os.listdir(ready_dir)):
                if f.lower().endswith((".glb", ".png", ".json")):
                    z.write(os.path.join(ready_dir, f), READY + "/" + f)
    say("")
    say("=" * 78)
    if not ready and not bad_list:
        say("  No encontré ninguna pieza. Poné tu .glb y tu .png en la carpeta de la parte del cuerpo")
        say("  (cabeza, cara, cuello, espalda, muneca_izquierda, muneca_derecha o cintura).")
    else:
        say("  RESUMEN: %d lista(s) para enviar, %d con problemas." % (len(ready), len(bad_list)))
        if ready:
            say("  Listas:        " + ", ".join(ready))
        if bad_list:
            say("  Para arreglar: " + ", ".join(bad_list))
        if ready:
            say("  Mandá el archivo '%s.zip' (o la carpeta '%s')" % (READY, READY))
            say("  a quien te pidió la pieza.")
    say("=" * 78)
    return 0 if not bad_list else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
