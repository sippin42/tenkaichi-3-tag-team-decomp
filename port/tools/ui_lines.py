#!/usr/bin/env python3
"""El texto del disco (translations/ui) para traductores: cada línea distinta una sola vez, en una planilla.

El catálogo inglés `gamedata/game-text/translations/ui/en.json` (lo escribe el juego al arrancar, desde el disco USA)
tiene 47.533 ids pero solo unas 6.750 líneas distintas: muchas tablas del disco repiten las mismas. Esta herramienta
saca cada línea distinta UNA vez a un CSV (planilla) y después escribe la traducción de vuelta en TODOS los ids que
comparten esa línea, en el formato `translations/ui/<código>.json` que lee el juego (port/src/gs/ui_text_translate.c).

    python3 port/tools/ui_lines.py exportar <ui/en.json> <salida.csv> [--previo VIEJO.csv|ui/<código>.json]
                                            [--separador coma|puntoycoma|tab]
    python3 port/tools/ui_lines.py importar <traduccion.csv> <código> --nombre NOMBRE [--orden N] [--salida ARCHIVO]

`exportar` se corre UNA vez, en la máquina que tiene el juego instalado (el dueño): el CSV que sale lleva todo lo que
hace falta (los ids incluidos), así el traductor no necesita el disco ni el juego para importar. El CSV y el .json que
se arman con él llevan el texto del disco: son datos del dueño del disco, NO se suben al repositorio.

Columnas del CSV (la primera fila son los nombres): clave (un número sacado del inglés: no se toca), usos (cuántos
ids tienen esa línea), ingles (no se toca), traduccion (lo único que se llena), nota (ayuda automática), ids (dónde
está la línea en el disco: no se toca). Un salto de línea dentro de una línea se escribe `\\n` (y una barra
invertida `\\\\`), así cada línea del juego es una sola celda de la planilla. Una traducción vacía = queda en inglés.
La fila "#total" es de control (cuenta los ids): si falta o cambia, el importador avisa que se perdieron filas.

`importar` revisa la planilla (que el inglés y los ids no se hayan tocado, que no falten filas), escribe el catálogo
con todos los ids y corre el verificador (port/tools/translation_check.py) sobre lo que escribió.
Dos corridas con la misma entrada dan los mismos bytes.
"""
import argparse
import collections
import csv
import hashlib
import importlib.util
import io
import json
import pathlib
import re
import sys

CONTROL = "#total"
COLUMNS = ["clave", "usos", "ingles", "traduccion", "nota", "ids"]
SEPARATORS = {"coma": ",", "puntoycoma": ";", "tab": "\t"}
# the game's own tags in a line (src/battle/col_c_b.c): kept as they are
TAG = re.compile(r"<(?:PAD|PADS|COL)=[^>]*>|<UB0>")
LOCALE = re.compile(r"[a-z]{2,3}(?:-[A-Za-z]{2,3})?")


class Problema(Exception):
    """Un error de la entrada, con el mensaje para el traductor."""


def clave(text):
    """La clave de una línea: FNV-1a de 64 bits de su inglés en UTF-8 ("L" y 16 cifras hexadecimales)."""
    h = 0xCBF29CE484222325
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return f"L{h:016x}"


def escapar(text):
    return text.replace("\\", "\\\\").replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t")


def desescapar(text):
    """La inversa de escapar; una barra invertida seguida de otra cosa es un error (Problema)."""
    out, i = [], 0
    while i < len(text):
        c = text[i]
        if c == "\\":
            nxt = text[i + 1:i + 2]
            if nxt not in ("\\", "n", "r", "t"):
                raise Problema(f"barra invertida suelta en \"{text}\" (un salto de línea es \\n; una barra, \\\\)")
            out.append({"\\": "\\", "n": "\n", "r": "\r", "t": "\t"}[nxt])
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def id_split(id_):
    """("pzs3us1/00448/3", 12) de "pzs3us1/00448/3/12" (la tabla y la línea, como las separa el juego)."""
    if "/" not in id_:
        raise Problema(f"id sin \"/\": {id_}")
    group, index = id_.rsplit("/", 1)
    if not group or not index.isdigit() or int(index) >= 16384 or (len(index) > 1 and index[0] == "0"):
        raise Problema(f"id que el juego no acepta: {id_}")
    return group, int(index)


def ids_comprimir(ids):
    """Los ids de una línea, cortos: "tabla:1-5,7;otra:3" (las tablas en el orden en que aparecen)."""
    groups = collections.OrderedDict()
    for id_ in ids:
        group, index = id_split(id_)
        if ";" in group or ":" in group:
            raise Problema(f"id con \";\" o \":\": {id_}")
        groups.setdefault(group, []).append(index)
    parts = []
    for group, ns in groups.items():
        ns.sort()
        runs, start, prev = [], ns[0], ns[0]
        for n in ns[1:] + [None]:
            if n is not None and n == prev + 1:
                prev = n
                continue
            runs.append(f"{start}-{prev}" if prev > start else str(start))
            if n is not None:
                start = prev = n
        parts.append(group + ":" + ",".join(runs))
    return ";".join(parts)


def ids_expandir(text):
    out = []
    for part in text.split(";"):
        group, sep, runs = part.rpartition(":")
        if not sep or not group:
            raise Problema(f"columna ids rota: \"{part[:60]}\"")
        for run in runs.split(","):
            a, _, b = run.partition("-")
            if not a.isdigit() or (b and not b.isdigit()):
                raise Problema(f"columna ids rota: \"{part[:60]}\"")
            lo, hi = int(a), int(b) if b else int(a)
            if hi < lo or hi >= 16384:
                raise Problema(f"columna ids rota: \"{part[:60]}\"")
            out.extend(f"{group}/{n}" for n in range(lo, hi + 1))
    return out


def resumen_ids(ids):
    """La firma de la fila de control: los ids ordenados, en un hash corto."""
    return hashlib.sha256("\n".join(sorted(ids)).encode("utf-8")).hexdigest()[:16]


def leer_json(path):
    """Un catálogo JSON; un id repetido es un error (el juego rechaza el catálogo entero)."""
    def pares(pairs):
        seen = set()
        for k, _ in pairs:
            if k in seen:
                raise Problema(f"{path}: el id \"{k}\" está dos veces (el juego rechaza el archivo entero)")
            seen.add(k)
        return dict(pairs)
    try:
        return json.loads(pathlib.Path(path).read_text(encoding="utf-8-sig"), object_pairs_hook=pares)
    except json.JSONDecodeError as e:
        raise Problema(f"{path}: no es un JSON válido (línea {e.lineno}, columna {e.colno}: {e.msg})")
    except UnicodeDecodeError:
        raise Problema(f"{path}: no está en UTF-8")


def nota(english):
    if english == "":
        return "vacía en el disco: dejala vacía"
    notes = []
    if not re.search(r"[A-Za-z]", TAG.sub("", english)):
        notes.append("sin letras: suele quedar igual")
    if TAG.search(english):
        notes.append("tiene marcas del juego <...=...>: copialas tal cual")
    if re.search(r"[\u3000-\u33ff\uff00-\uffef\u4e00-\u9fff]", TAG.sub("", english)):
        notes.append("tiene un símbolo especial del juego: copialo tal cual")
    if "\n" in english:
        notes.append(f"{english.count(chr(10)) + 1} renglones")
    return "; ".join(notes)


def previas(path):
    """Traducciones de antes, por clave: de un CSV de esta herramienta o de un catálogo ui/<código>.json."""
    path = pathlib.Path(path)
    if path.suffix.lower() == ".csv":
        return {row["clave"]: desescapar(row["traduccion"]) for row in leer_csv(path)[1] if row["clave"] != CONTROL}
    by = collections.defaultdict(collections.Counter)
    for row in leer_json(path).get("labels", {}).values():
        if isinstance(row, dict) and row.get("text") and row.get("text") != row.get("original"):
            by[row["original"]][row["text"]] += 1
    # la más usada (si un catálogo tenía la misma línea traducida de dos maneras, gana la de más ids)
    return {clave(o): sorted(c.items(), key=lambda kv: (-kv[1], kv[0]))[0][0] for o, c in by.items()}


def exportar(a):
    data = leer_json(a.ingles)
    labels = data.get("labels")
    if not isinstance(labels, dict) or not labels:
        raise Problema(f"{a.ingles}: no tiene \"labels\"")
    lines = collections.OrderedDict()
    for id_, row in labels.items():
        if not isinstance(row, dict) or not isinstance(row.get("original"), str):
            raise Problema(f"{a.ingles}: {id_}: le falta \"original\"")
        id_split(id_)
        lines.setdefault(row["original"], []).append(id_)
    keys = {}
    for english in lines:
        k = clave(english)
        if k in keys:
            raise Problema(f"dos líneas con la misma clave {k} (no debería pasar): \"{keys[k]}\" y \"{english}\"")
        keys[k] = english
    old = previas(a.previo) if a.previo else {}
    rows = [{"clave": CONTROL, "usos": str(len(labels)), "ingles": "", "traduccion": "",
             "nota": "fila de control: no la borres ni la cambies", "ids": resumen_ids(labels)}]
    for english, ids in lines.items():
        k = clave(english)
        rows.append({"clave": k, "usos": str(len(ids)), "ingles": escapar(english),
                     "traduccion": escapar(old.get(k, "")) if english else "", "nota": nota(english),
                     "ids": ids_comprimir(ids)})
    buf = io.StringIO()
    w = csv.DictWriter(buf, fieldnames=COLUMNS, delimiter=SEPARATORS[a.separador], lineterminator="\r\n",
                       quoting=csv.QUOTE_MINIMAL)
    w.writeheader()
    w.writerows(rows)
    out = pathlib.Path(a.salida)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(b"\xef\xbb\xbf" + buf.getvalue().encode("utf-8"))  # (con BOM: Excel y LibreOffice ven UTF-8)
    done = sum(1 for r in rows[1:] if r["traduccion"])
    print(f"{out}: {len(lines)} líneas distintas ({len(labels)} ids), {done} ya traducidas")


def leer_csv(path):
    """(separador, filas) de un CSV de esta herramienta; Problema si sus columnas no son las de exportar."""
    try:
        text = pathlib.Path(path).read_bytes().decode("utf-8-sig")
    except UnicodeDecodeError:
        raise Problema(f"{path}: no está en UTF-8 (en la planilla: guardar como CSV, codificación UTF-8)")
    first = text.split("\n", 1)[0]
    sep = max((first.count(s), s) for s in (",", ";", "\t"))[1]
    reader = csv.DictReader(io.StringIO(text, newline=""), delimiter=sep)
    missing = [c for c in ("clave", "ingles", "traduccion", "ids") if c not in (reader.fieldnames or [])]
    if missing:
        raise Problema(f"{path}: faltan las columnas {', '.join(missing)} (¿la primera fila cambió?)")
    rows = []
    for row in reader:
        if all(not (v or "").strip() for k, v in row.items() if k is not None):
            continue  # (una fila en blanco que agregó la planilla)
        rows.append({k: (row.get(k) or "") for k in COLUMNS})
    return sep, rows


def leer_traduccion(path):
    """{id: (inglés, traducción)} de un CSV, revisado: Problema con la lista de errores si algo se rompió."""
    _, rows = leer_csv(path)
    errors, out, control = [], {}, None
    seen_keys = set()
    for n, row in enumerate(rows, 2):
        where = f"{path}: fila {n}"
        if row["clave"] == CONTROL:
            control = row
            continue
        try:
            english = desescapar(row["ingles"])
            text = desescapar(row["traduccion"])
            ids = ids_expandir(row["ids"])
        except Problema as e:
            errors.append(f"{where}: {e}")
            continue
        if clave(english) != row["clave"]:
            errors.append(f"{where}: clave {row['clave']}: la columna ingles cambió (tiene que quedar como salió): "
                          f"\"{row['ingles'][:60]}\"")
            continue
        if row["clave"] in seen_keys:
            errors.append(f"{where}: la clave {row['clave']} está dos veces")
            continue
        seen_keys.add(row["clave"])
        if english == "" and text != "":
            errors.append(f"{where}: la línea vacía del disco tiene que quedar vacía")
        for id_ in ids:
            if id_ in out:
                errors.append(f"{where}: el id {id_} está en dos filas")
            out[id_] = (english, text)
    if control is None:
        errors.append(f"{path}: falta la fila de control \"{CONTROL}\" (¿se borraron filas?)")
    elif control["usos"] != str(len(out)) or control["ids"] != resumen_ids(out):
        errors.append(f"{path}: la fila de control no coincide: el CSV tiene {len(out)} ids y tenía que tener "
                      f"{control['usos']} (¿se borraron o duplicaron filas, o se tocó la columna ids?)")
    if errors:
        raise Problema("\n".join(errors))
    return out


def catalogo(rows, locale, name, order, source):
    """Los bytes de translations/ui/<locale>.json: la cabecera primero (el juego lee solo los primeros 4 KB para la
    lista de idiomas), los ids por tabla y número de línea."""
    def orden(id_):
        group, index = id_split(id_)
        return group, index
    head = [("schema_version", 1), ("labels_version", 1), ("translation_version", 1), ("labels_count", len(rows)),
            ("locale", locale), ("name", name), ("order", order), ("source", source)]
    out = ["{"]
    out += [f"  {json.dumps(k)}: {json.dumps(v, ensure_ascii=False)}," for k, v in head]
    out.append('  "labels": {')
    ids = sorted(rows, key=orden)
    for i, id_ in enumerate(ids):
        english, text = rows[id_]
        text = text if text != english else ""
        out.append(f"    {json.dumps(id_, ensure_ascii=False)}: {{\"original\": {json.dumps(english, ensure_ascii=False)}, "
                   f"\"text\": {json.dumps(text, ensure_ascii=False)}}}" + ("," if i + 1 < len(ids) else ""))
    out += ["  }", "}", ""]
    return "\n".join(out).encode("utf-8")


def importar(a):
    if not LOCALE.fullmatch(a.codigo):
        raise Problema(f"código de idioma \"{a.codigo}\" no válido: dos o tres letras minúsculas, y opcionalmente un "
                       "guion y la región (es, fr, de, it, pt-BR)")
    if not a.nombre or len(a.nombre.encode("utf-8")) >= 64:
        raise Problema("--nombre: el nombre del idioma como se ve en la lista (Español, Português (Brasil)...), "
                       "menos de 64 bytes")
    rows = leer_traduccion(a.csv)
    out = pathlib.Path(a.salida or f"translations/ui/{a.codigo}.json")
    data = catalogo(rows, a.codigo, a.nombre, a.orden, "translation (port/tools/ui_lines.py)")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    lines = {e: t for e, t in rows.values()}
    done = sum(1 for e, t in lines.items() if t and t != e)
    print(f"{out}: {len(rows)} ids, {len(lines)} líneas distintas, {done} traducidas")
    if not a.sin_verificar:
        spec = importlib.util.spec_from_file_location(
            "translation_check", pathlib.Path(__file__).resolve().with_name("translation_check.py"))
        check = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(check)
        return check.main([str(out)])
    return 0


def main(argv=None):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("exportar", help="el catálogo inglés a un CSV de líneas distintas")
    e.add_argument("ingles", help="gamedata/game-text/translations/ui/en.json")
    e.add_argument("salida", help="el CSV a escribir")
    e.add_argument("--previo", help="un CSV anterior o un ui/<código>.json: sus traducciones se copian")
    e.add_argument("--separador", choices=sorted(SEPARATORS), default="coma")
    i = sub.add_parser("importar", help="un CSV traducido a translations/ui/<código>.json")
    i.add_argument("csv")
    i.add_argument("codigo", help="el código del idioma: es, fr, de, it, pt-BR")
    i.add_argument("--nombre", required=True, help="el nombre que se ve en la lista de idiomas (Español...)")
    i.add_argument("--orden", type=int, default=2, help="lugar en la lista de idiomas (menor primero; inglés = 1)")
    i.add_argument("--salida", help="el archivo a escribir (por omisión translations/ui/<código>.json, acá)")
    i.add_argument("--sin-verificar", action="store_true", help="no correr el verificador al final")
    a = ap.parse_args(argv)
    try:
        return exportar(a) or 0 if a.cmd == "exportar" else importar(a)
    except Problema as p:
        print(f"ERROR: {p}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
