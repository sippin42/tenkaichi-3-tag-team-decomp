#!/usr/bin/env python3
"""Accessories, part 296: builds the modders' package "Accesorios BT3" (one folder, zipped).

    python tools/modder_package/build_package.py --python-zip python-3.14.10-embed-amd64.zip --out Accesorios.zip
                                                 [--stage <folder>]

--python-zip: the Windows "embeddable package" (64-bit) of python.org, downloaded by hand (it is not in the
repository); its SHA-256 must be EMBED_SHA256 below (the one python.org publishes for that file). It is unzipped
unchanged into herramientas/python (its LICENSE.txt included): the modder runs COMPROBAR.bat with it and installs
nothing. The package (everything from this repository; nothing of the game):

    Accesorios BT3/
      LEEME.txt                    the one-page guide in Spanish (UTF-8 with BOM, CRLF: Notepad reads it)
      COMPROBAR.bat                double click: checks every piece (ASCII, CRLF)
      autor.txt                    empty: the modder writes his name (one line)
      cabeza/ ... cintura/         one folder per body part, each with its PLANTILLA_<folder>_ES.glb and _EN.glb
                                   (the same template, its texts in Spanish / in English; part 296b)
      plantillas/                  maniqui_completo.glb (the whole mannequin) and ejemplo/ (the example glasses)
      herramientas/                comprobar.py, acc_convert.py, acc_es.py, vista_previa.py, acc_sheet.py, python/
      ayuda tecnica/               GUIDE_ES.md, GUIDE_EN.md (the long technical guide)
"""
import hashlib
import os
import shutil
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
TEMPLATE = os.path.join(TOOLS, "modder_template")
sys.path.insert(0, TOOLS)
import acc_es  # noqa: E402

EMBED_NAME = "python-3.14.10-embed-amd64.zip"
EMBED_SHA256 = "90905e64a840557d8c1bc4f5b74db3d7ee85e3ffb217611cac1c7813acea4159"
ROOT_NAME = "Accesorios BT3"


def text_copy(src, dst, bom=False):
    """Copies a text file with CRLF line ends (and a UTF-8 BOM when asked)."""
    s = open(src, "r", encoding="utf-8-sig").read().replace("\r\n", "\n").replace("\n", "\r\n")
    with open(dst, "w", encoding="utf-8-sig" if bom else "utf-8", newline="") as f:
        f.write(s)


def build(python_zip, stage):
    data = open(python_zip, "rb").read()
    got = hashlib.sha256(data).hexdigest()
    if got != EMBED_SHA256:
        sys.exit("%s: SHA-256 %s, expected %s (%s from python.org)" % (python_zip, got, EMBED_SHA256, EMBED_NAME))
    root = os.path.join(stage, ROOT_NAME)
    if os.path.isdir(root):
        shutil.rmtree(root)
    os.makedirs(root)
    text_copy(os.path.join(HERE, "LEEME.txt"), os.path.join(root, "LEEME.txt"), bom=True)
    bat = open(os.path.join(HERE, "COMPROBAR.bat"), "rb").read()
    bat.decode("ascii")                                     # must stay ASCII
    open(os.path.join(root, "COMPROBAR.bat"), "wb").write(bat.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n"))
    open(os.path.join(root, "autor.txt"), "wb").close()
    for folder, part in acc_es.FOLDERS:
        os.makedirs(os.path.join(root, folder))
        # (part 296b) the same template twice: its texts in Spanish (_ES) and in English (_EN)
        shutil.copyfile(os.path.join(TEMPLATE, "template_%s_es.glb" % part),
                        os.path.join(root, folder, "PLANTILLA_%s_ES.glb" % folder))
        shutil.copyfile(os.path.join(TEMPLATE, "template_%s.glb" % part),
                        os.path.join(root, folder, "PLANTILLA_%s_EN.glb" % folder))
    pl = os.path.join(root, "plantillas")
    os.makedirs(os.path.join(pl, "ejemplo"))
    shutil.copyfile(os.path.join(TEMPLATE, "mannequin_reference.glb"), os.path.join(pl, "maniqui_completo.glb"))
    shutil.copyfile(os.path.join(TEMPLATE, "example", "glasses.glb"), os.path.join(pl, "ejemplo", "anteojos.glb"))
    shutil.copyfile(os.path.join(TEMPLATE, "example", "glasses.png"), os.path.join(pl, "ejemplo", "anteojos.png"))
    tools = os.path.join(root, "herramientas")
    os.makedirs(tools)
    for f in ("comprobar.py", "vista_previa.py"):
        shutil.copyfile(os.path.join(HERE, f), os.path.join(tools, f))
    for f in ("acc_convert.py", "acc_es.py", "acc_sheet.py"):
        shutil.copyfile(os.path.join(TOOLS, f), os.path.join(tools, f))
    with zipfile.ZipFile(python_zip) as z:
        z.extractall(os.path.join(tools, "python"))
    text_copy(os.path.join(HERE, "LEEME_python.txt"), os.path.join(tools, "LEEME_python.txt"), bom=True)
    help_dir = os.path.join(root, "ayuda tecnica")
    os.makedirs(help_dir)
    for f in ("GUIDE_ES.md", "GUIDE_EN.md"):
        text_copy(os.path.join(TEMPLATE, f), os.path.join(help_dir, f), bom=True)
    return root


def zip_folder(stage, out):
    if os.path.isfile(out):
        os.remove(out)
    try:      # tar.exe (Windows 10+) writes a standard .zip that Windows' "Extract all" opens
        subprocess.run(["tar.exe", "-a", "-c", "-f", out, "-C", stage, ROOT_NAME], check=True)
    except (OSError, subprocess.CalledProcessError):
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
            for d, dirs, files in os.walk(os.path.join(stage, ROOT_NAME)):
                rel = os.path.relpath(d, stage).replace(os.sep, "/")
                z.write(d, rel + "/")
                for f in sorted(files):
                    z.write(os.path.join(d, f), rel + "/" + f)


def main(argv):
    args = list(argv)
    opts = {}
    for key in ("--python-zip", "--out", "--stage"):
        if key in args:
            i = args.index(key)
            opts[key] = args[i + 1]
            del args[i:i + 2]
    if "--python-zip" not in opts or "--out" not in opts or args:
        print(__doc__)
        return 2
    stage = opts.get("--stage") or os.path.splitext(os.path.abspath(opts["--out"]))[0] + "_stage"
    os.makedirs(stage, exist_ok=True)
    root = build(opts["--python-zip"], stage)
    zip_folder(stage, os.path.abspath(opts["--out"]))
    print("folder %s\nzip    %s (%d bytes)" % (root, opts["--out"], os.path.getsize(opts["--out"])))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
