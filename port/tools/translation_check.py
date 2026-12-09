#!/usr/bin/env python3
"""Verificador de una traducción: revisa los archivos de un idioma antes de probarlos en el juego.

    python3 port/tools/translation_check.py ARCHIVO... [--factor 1.4] [--lineas-libres]
                                            [--plantilla port.json] [--ingles ui/en.json] [--fuentes CARPETA]

ARCHIVO puede ser:
  - translations/port/<código>.json  los menús del port (online, Tag Team, entrenamiento, mensajes del port);
  - translations/ui/<código>.json    el texto del disco (lo escribe port/tools/ui_lines.py importar);
  - un .csv de port/tools/ui_lines.py (la planilla del texto del disco, antes de importarla).

ERROR (grave: el código de salida es 1) cuando el juego no usaría la línea o el archivo, o la mostraría mal:
  - el archivo no es un JSON válido, tiene un id repetido, le falta "original" / "text", su cabecera no sirve
    (schema_version 1, "locale" igual al nombre del archivo, "name" para la lista de idiomas);
  - la traducción perdió o cambió: los %d / %s / %02d (en su orden), los {nombre}, las marcas del juego
    (<PAD=...>, <PADS=...>, <COL=...>, <UB0>), sus símbolos especiales (㌧...), lo que "keep" pide (el 0 del aviso
    del Tag Team), o la cantidad de renglones (\\n y |; con --lineas-libres es solo un aviso);
  - una letra que la letra (fuente) por omisión de ese texto no tiene;
  - más larga de lo que el juego acepta (una línea del port: 1023 bytes; del menú de entrenamiento: 319; la ventana
    del menú principal: 157 letras; una línea del disco: 4095 letras);
  - en la planilla: la columna inglés o ids tocada, filas borradas o repetidas.
AVISO (no cambia el código de salida):
  - un renglón más largo que el del inglés más de --factor veces (1,4 por omisión): puede no entrar;
  - una letra que solo falta en una letra opcional (la "Original" del juego, la letra Tag Team, otra de la lista);
  - la misma línea inglesa traducida de dos maneras; claves que el juego no conoce o ya no tiene; líneas que faltan.

Las claves se comparan con lo que el juego tiene: para port/, la plantilla que arma port/tools/tbo_strings.py desde
el código (o --plantilla); para ui/, el catálogo inglés si se da --ingles. Las letras: las fuentes de
port/third_party/fonts (o --fuentes, la carpeta fonts/ de una versión del juego).
"""
import argparse
import ast
import collections
import importlib.util
import json
import pathlib
import re
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def _load(name):
    spec = importlib.util.spec_from_file_location(name, HERE / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


ui_lines = _load("ui_lines")
TAG = ui_lines.TAG
SPECIAL = re.compile(r"[†‡　-㏿一-鿿＀-￯]")
NAME = re.compile(r"\{[^{}]*\}")
SLOT = re.compile(r"%[-+#0-9.]*l?[dsuxXf]")
# The game's own lettering ("Original": the disc's font sheet, TRANSLATION_RECON.md §3.2): ASCII, Latin-1 and a few
# more, and the symbols the disc's English text uses. (A letter the English line itself has is always drawable.)
GAME_SHEET = (set(map(chr, range(0x20, 0x7F))) | set(map(chr, range(0xA0, 0x100))) | set("ĄąĘęĮįĲĳŒœŞŲųŸ")
              | set("’“”…†‡←↑→↓⇒∞□△○★♂♪×®　㌧"))
MENU_DEFAULT = "dejavu/DejaVuSansCondensed-Bold.ttf"  # the Menu font the game starts with (docs/port/menu_font.md)
TEXT_DEFAULT = "dejavu/DejaVuSansCondensed.ttf"  # the Dialogue / UI font it starts with
LIMITS = {"port": 1023, "training": 319}  # bytes of UTF-8 the game takes (menu_translation.c, port_trainmenu.c)


# ------------------------------------------------------------------------------------------------ the fonts
def ttf_chars(path):
    """The characters a TrueType file maps to a glyph (its cmap: format 12, else format 4)."""
    data = pathlib.Path(path).read_bytes()
    num = struct.unpack_from(">H", data, 4)[0]
    tables = {data[12 + 16 * i:16 + 16 * i]: struct.unpack_from(">II", data, 20 + 16 * i) for i in range(num)}
    base = tables[b"cmap"][0]
    subs = {}
    for i in range(struct.unpack_from(">H", data, base + 2)[0]):
        plat, enc, off = struct.unpack_from(">HHI", data, base + 4 + 8 * i)
        subs[(plat, enc)] = base + off
    out = set()
    for key in ((3, 10), (0, 4), (0, 6)):
        if key in subs and struct.unpack_from(">H", data, subs[key])[0] == 12:
            t = subs[key]
            for g in range(struct.unpack_from(">I", data, t + 12)[0]):
                lo, hi, glyph = struct.unpack_from(">III", data, t + 16 + 12 * g)
                out.update(chr(c) for c in range(lo, hi + 1) if glyph + (c - lo) != 0)
            return out
    for key in ((3, 1), (0, 3), (0, 1), (0, 0)):
        if key in subs and struct.unpack_from(">H", data, subs[key])[0] == 4:
            t = subs[key]
            seg = struct.unpack_from(">H", data, t + 6)[0] // 2
            ends = struct.unpack_from(f">{seg}H", data, t + 14)
            starts = struct.unpack_from(f">{seg}H", data, t + 16 + 2 * seg)
            deltas = struct.unpack_from(f">{seg}h", data, t + 16 + 4 * seg)
            ro_at = t + 16 + 6 * seg
            ranges = struct.unpack_from(f">{seg}H", data, ro_at)
            for s in range(seg):
                for c in range(starts[s], ends[s] + 1):
                    if c == 0xFFFF:
                        continue
                    if ranges[s] == 0:
                        glyph = (c + deltas[s]) & 0xFFFF
                    else:
                        at = ro_at + 2 * s + ranges[s] + 2 * (c - starts[s])
                        glyph = struct.unpack_from(">H", data, at)[0]
                        glyph = (glyph + deltas[s]) & 0xFFFF if glyph else 0
                    if glyph:
                        out.add(chr(c))
            return out
    raise ValueError("no cmap Unicode")


class Fuentes:
    """What each kind of text can be drawn with: the default font (missing = error) and the optional ones."""

    def __init__(self, folder=None):
        self.note = None
        folder = pathlib.Path(folder) if folder else ROOT / "port/third_party/fonts"
        self.menu, self.text = {}, {}  # file: (name, chars)
        try:
            for line in (folder / "fonts.tsv").read_text(encoding="utf-8").splitlines():
                if not line.strip() or line.startswith("#"):
                    continue
                cols = line.split("\t")
                use = int(cols[2]) if len(cols) > 2 and cols[2].strip().isdigit() else 3
                chars = ttf_chars(folder / cols[0])
                if use & 1:
                    self.menu[cols[0]] = (cols[1], chars)
                if use & 2:
                    self.text[cols[0]] = (cols[1], chars)
        except (OSError, ValueError, KeyError, struct.error) as e:
            self.note = (f"no se pudieron leer las fuentes de {folder} ({e}): las letras se revisan contra Latin-1 "
                         "(--fuentes CARPETA: la carpeta fonts/ del juego)")
            latin = GAME_SHEET | set(map(chr, range(0x100, 0x180)))
            self.menu = {MENU_DEFAULT: ("Latin-1", latin)}
            self.text = {TEXT_DEFAULT: ("Latin-1", latin)}
        self.tagteam = None
        try:  # the Tag Team bitmap font (an option of the Menu font): its letters are in bitmap_font.py's SHEETS
            tree = ast.parse((HERE / "bitmap_font.py").read_text(encoding="utf-8"))
            for node in tree.body:
                if isinstance(node, ast.Assign) and any(getattr(t, "id", "") == "SHEETS" for t in node.targets):
                    sheets = ast.literal_eval(node.value)
                    self.tagteam = set("".join("".join(rows) for _, rows in sheets)) | {" "}
        except (OSError, SyntaxError, ValueError):
            pass

    @staticmethod
    def _split(fonts, default):
        main = fonts.get(default) or next(iter(fonts.values()))
        return main, [v for k, v in fonts.items() if v is not main]

    def revisar(self, chars, draw):
        """[(level, reason)] for the characters a translation adds."""
        out = []
        chars = sorted(chars)
        if not chars:
            return out
        if draw == "menu":
            (name, have), others = self._split(self.menu, MENU_DEFAULT)
        else:
            (name, have), others = self._split(self.text, TEXT_DEFAULT)
            if draw != "port":
                others = others + [("Original (la letra del juego)", GAME_SHEET)]
        if draw == "window_latin":
            bad = [c for c in chars if ord(c) > 0x7FF]
            if bad:
                out.append(("ERROR", f"esta ventana solo muestra letras hasta U+07FF: {muestra(bad)}"))
                chars = [c for c in chars if ord(c) <= 0x7FF]
        bad = [c for c in chars if c not in have]
        if bad:
            out.append(("ERROR", f"la letra {name} (la que usa el juego) no tiene {muestra(bad)}"))
        for other, oset in others:
            miss = [c for c in chars if c not in oset and c not in bad]
            if miss:
                out.append(("AVISO", f"con la letra {other} no se ve {muestra(miss)}"))
        if draw == "menu" and self.tagteam is not None:
            miss = [c for c in chars if c not in self.tagteam and c not in bad]
            if miss:
                out.append(("AVISO", f"con la letra Tag Team (opcional) no se ve {muestra(miss)}"))
        return out


def muestra(chars):
    return ", ".join(f"«{c}» (U+{ord(c):04X})" for c in chars)


# ------------------------------------------------------------------------------------------------ one line
def c_slots(s):
    """menu_translation.c tr_slots: (the slots' letters, a stray % that is no slot)."""
    out, stray, i = [], False, 0
    while i < len(s):
        if s[i] != "%":
            i += 1
            continue
        if s[i + 1:i + 2] == "%":
            i += 2
            continue
        t = i + 1
        while t < len(s) and s[t] in "-+#0123456789.":
            t += 1
        if t < len(s) and s[t] == "l":
            t += 1
        if t < len(s) and s[t] in "dsuxXf":  # (part idioma102: f, F1's %.1f)
            out.append(s[t])
            i = t + 1
        else:
            stray = True
            i += 1
    return out, stray


def c_slots_same(a, b):
    """menu_translation.c tr_slots_same: 1 when the game takes b as a translation of a (an online-menu line)."""
    sa, stray_a = c_slots(a)
    sb, stray_b = c_slots(b)
    na = -1 if stray_a else len(sa)
    if na > 0:
        if stray_b or len(sb) != na or sa != sb:
            return False
    elif sb:
        return False
    i = a.find("{")
    while i >= 0:
        e = a.find("}", i)
        if e < 0 or e - i >= 64:
            break
        if a[i:e + 1] not in b:
            return False
        i = a.find("{", i + 1)
    return True


def renglones(s):
    return [p for p in re.split(r"\n|\|", s)]


def revisar_linea(original, text, draw, kind, keep, opts, fuentes):
    """[(level, reason)] for one translated line. kind: "tbo" / "f1" / "training" / "fixed" / "ui"."""
    out = []
    if "﻿" in text or "\x00" in text:
        out.append(("ERROR", "tiene un carácter invisible U+FEFF o U+0000 (el juego rechaza el archivo)"))
    # the numbers and names the game puts in
    if kind == "ui":
        if SLOT.findall(original) != SLOT.findall(text):
            out.append(("AVISO", f"los % no son los del inglés ({' '.join(SLOT.findall(original)) or 'ninguno'})"))
    elif not c_slots_same(original, text):
        lost = sorted(set(NAME.findall(original)) - set(NAME.findall(text)))
        sa = " ".join("%" + c for c in c_slots(original)[0])
        why = f"faltan {', '.join(lost)}" if lost else f"los %d / %s tienen que ser los del inglés, en su orden ({sa or 'ninguno'})"
        out.append(("ERROR", why + (": el juego no usa esta traducción" if kind in ("tbo", "f1") else "")))
    extra = sorted(set(NAME.findall(text)) - set(NAME.findall(original)))
    if extra and kind != "ui":
        out.append(("ERROR", f"{', '.join(extra)} no está en el inglés (se vería tal cual)"))
    # the game's tags and symbols
    ta, tb = collections.Counter(TAG.findall(original)), collections.Counter(TAG.findall(text))
    if ta != tb:
        parts = [f"faltan {' '.join(sorted((ta - tb).elements()))}" if ta - tb else "",
                 f"sobran {' '.join(sorted((tb - ta).elements()))}" if tb - ta else ""]
        out.append(("ERROR", "marcas del juego distintas del inglés: " + "; ".join(p for p in parts if p)))
    sa = collections.Counter(SPECIAL.findall(TAG.sub("", original)))
    sb = collections.Counter(SPECIAL.findall(TAG.sub("", text)))
    if sa != sb:
        out.append(("ERROR", f"los símbolos especiales del juego tienen que quedar como en el inglés: "
                             f"{''.join(sorted(sa.elements())) or 'ninguno'}"))
    for k in keep or []:
        if k not in text:
            out.append(("ERROR", f"tiene que tener \"{k}\" (el juego pone ahí un número)"))
    # lines
    for sep, name in (("\n", "saltos de línea (\\n)"), ("|", "saltos de línea (|)")):
        if original.count(sep) != text.count(sep):
            out.append(("AVISO" if opts.lineas_libres else "ERROR",
                        f"{name}: el inglés tiene {original.count(sep)}, la traducción {text.count(sep)}"))
    lo = max(len(x) for x in renglones(original))
    lt = max(len(x) for x in renglones(text))
    if lt > opts.factor * lo and lt - lo >= 2:
        out.append(("AVISO", f"renglón más largo que el inglés: {lt} letras contra {lo} (más de "
                             f"×{str(opts.factor).replace('.', ',')}): puede no entrar"))
    # sizes the game takes
    size = len(text.encode("utf-8"))
    if kind in ("tbo", "f1", "fixed") and size > LIMITS["port"]:
        out.append(("ERROR", f"{size} bytes: el juego no usa líneas de más de {LIMITS['port']}"))
    if kind == "training" and size > LIMITS["training"]:
        out.append(("ERROR", f"{size} bytes: el menú de entrenamiento la corta en {LIMITS['training']}"))
    if draw == "window_latin" and len(text) > 157:
        out.append(("ERROR", f"{len(text)} letras: esta ventana muestra 157 como mucho"))
    if kind == "ui" and len(text.encode("utf-16-le")) // 2 >= 4096:
        out.append(("ERROR", "más de 4095 letras: el juego rechaza el archivo entero"))
    # letters
    new = set(TAG.sub("", text)) - set(original) - {"\n"}
    out += fuentes.revisar(new, draw)
    return out


# ------------------------------------------------------------------------------------------------ the files
class Informe:
    def __init__(self):
        self.items = []
        self.errores = self.avisos = 0

    def add(self, archivo, clave, nivel, motivo, ingles=None):
        if nivel == "ERROR":
            self.errores += 1
        else:
            self.avisos += 1
        ref = f" («{ingles[:50].replace(chr(10), ' / ')}{'...' if len(ingles) > 50 else ''}»)" if ingles else ""
        self.items.append(f"{archivo}: {clave}: {nivel}: {motivo}{ref}")


def cabecera(data, archivo, inf, ui):
    stem = pathlib.Path(archivo).stem
    if not ui_lines.LOCALE.fullmatch(stem):
        inf.add(archivo, "(archivo)", "ERROR", f"el nombre tiene que ser <código>.json (es.json, pt-BR.json): \"{stem}\"")
    if data.get("schema_version") != 1 or isinstance(data.get("schema_version"), bool):
        inf.add(archivo, "schema_version", "ERROR", "tiene que ser 1")
    if data.get("locale") != stem:
        inf.add(archivo, "locale", "ERROR", f"tiene que ser \"{stem}\", igual que el nombre del archivo "
                                             f"(dice \"{data.get('locale')}\")")
    name = data.get("name")
    if not isinstance(name, str) or not name or len(name.encode("utf-8")) >= 64:
        inf.add(archivo, "name", "ERROR", "falta el nombre del idioma (menos de 64 bytes): sin él no aparece en la lista")
    order = data.get("order")
    if order is not None and (not isinstance(order, int) or isinstance(order, bool) or order < 0):
        inf.add(archivo, "order", "ERROR", "tiene que ser un número entero, 0 o más")
    if not isinstance(data.get("labels"), dict) or not data["labels"]:
        inf.add(archivo, "labels", "ERROR", "falta \"labels\" con las líneas")
        return False
    if ui:  # the language list reads only the first 4 KB of a ui file, up to "labels"
        raw = pathlib.Path(archivo).read_bytes()[:4096]
        at = raw.find(b'"labels"')
        if at < 0 or any(raw.find(k, 0, at) < 0 for k in (b'"name"', b'"locale"', b'"schema_version"')):
            inf.add(archivo, "(cabecera)", "ERROR", "\"schema_version\", \"locale\" y \"name\" tienen que ir antes "
                                                    "de \"labels\" (al principio del archivo): si no, no aparece en la lista")
    return True


def filas(data, archivo, inf):
    """The rows with "original" and "text" (a row without them makes the game refuse the whole file)."""
    out = collections.OrderedDict()
    for key, row in data["labels"].items():
        if not isinstance(row, dict) or not isinstance(row.get("original"), str) or not isinstance(row.get("text"), str):
            inf.add(archivo, key, "ERROR", "le falta \"original\" o \"text\" (el juego rechaza el archivo entero)")
            continue
        out[key] = row
    return out


def plantilla_port(path):
    if path:
        return {k: r for k, r in ui_lines.leer_json(path).get("labels", {}).items() if isinstance(r, dict)}
    tbo = _load("tbo_strings")
    try:
        return tbo.template()
    except OSError:
        return None


def revisar_port(archivo, data, opts, inf, fuentes, cuenta):
    if pathlib.Path(archivo).stat().st_size > 1024 * 1024:
        inf.add(archivo, "(archivo)", "ERROR", "pesa más de 1 MB: el juego no lo lee")
    if not cabecera(data, archivo, inf, False):
        return
    rows = filas(data, archivo, inf)
    plant = plantilla_port(opts.plantilla)
    tbo = _load("tbo_strings")
    english = {r["original"]: k for k, r in (plant or {}).items() if k.startswith("tbo/")}
    english_f1 = {r["original"]: k for k, r in (plant or {}).items() if k.startswith("f1/")}  # (part idioma102)
    if plant is None:
        inf.items.append(f"{archivo}: (sin plantilla: no se comparan las claves; --plantilla ARCHIVO)")
    by_english = collections.defaultdict(set)
    by_english_f1 = collections.defaultdict(set)
    lines = lines_f1 = 0
    for key, row in rows.items():
        original, text = row["original"], row["text"]
        ref = (plant or {}).get(key)
        if key.startswith("tbo/"):
            kind = "tbo"
            if tbo.line_id(original) != key:
                inf.add(archivo, key, "AVISO", f"la clave no es la de su inglés ({tbo.line_id(original)}); el juego "
                                               "busca por el inglés, así que da igual", original)
            if plant is not None and original not in english:
                inf.add(archivo, key, "AVISO", "línea que el juego ya no tiene (sobra)", original)
            ref = (plant or {}).get(english.get(original, key))
        elif key.startswith("f1/"):  # (part idioma102) the settings window's lines: by their English, a table of their own
            kind = "f1"
            if tbo.line_id(original, "f1/") != key:
                inf.add(archivo, key, "AVISO", f"la clave no es la de su inglés ({tbo.line_id(original, 'f1/')}); el juego "
                                               "busca por el inglés, así que da igual", original)
            if plant is not None and original not in english_f1:
                inf.add(archivo, key, "AVISO", "línea que el juego ya no tiene (sobra)", original)
            ref = (plant or {}).get(english_f1.get(original, key))
        elif key.startswith("training/"):
            kind = "training"
            if plant is not None and ref is None:
                inf.add(archivo, key, "AVISO", "clave que el juego no conoce (sobra)", original)
            elif ref is not None and ref["original"] != original:
                inf.add(archivo, key, "AVISO", f"el inglés de esta línea ahora es \"{ref['original']}\"", original)
        else:
            kind = "fixed"
            if plant is not None and ref is None:
                inf.add(archivo, key, "AVISO", "clave que el juego no conoce (sobra)", original)
            elif ref is not None and ref["original"] != original:
                inf.add(archivo, key, "ERROR", f"el juego no usa esta traducción: el inglés tiene que ser exactamente "
                                               f"\"{ref['original']}\"", original)
        cuenta["total"] += 1
        if not text or text == original:
            continue
        cuenta["hechas"] += 1
        if kind == "f1":
            lines_f1 += 1
            by_english_f1[original].add(text)
        elif kind != "fixed":
            lines += 1
        if kind == "tbo":
            by_english[original].add(text)
        draw = row.get("draw") or (ref or {}).get("draw") or {"tbo": "menu", "training": "window"}.get(kind, "port")
        keep = row.get("keep") or (ref or {}).get("keep")
        for nivel, motivo in revisar_linea(original, text, draw, kind, keep, opts, fuentes):
            inf.add(archivo, key, nivel, motivo, original)
    for original, texts in by_english.items():
        if len(texts) > 1:
            inf.add(archivo, tbo.line_id(original), "AVISO", f"la misma línea inglesa traducida de {len(texts)} maneras "
                                                             "(el juego usa la última)", original)
    for original, texts in by_english_f1.items():
        if len(texts) > 1:
            inf.add(archivo, tbo.line_id(original, "f1/"), "AVISO", f"la misma línea inglesa traducida de {len(texts)} "
                                                                    "maneras (el juego usa la última)", original)
    if lines_f1 > 2048:
        inf.add(archivo, "(archivo)", "ERROR", f"{lines_f1} líneas de F1 traducidas: el juego toma 2048 como mucho")
    if lines > 2048:
        inf.add(archivo, "(archivo)", "ERROR", f"{lines} líneas traducidas: el juego toma 2048 como mucho")
    if plant is not None:
        have = set(rows) | {english[r["original"]] for r in rows.values() if r["original"] in english} |             {english_f1[r["original"]] for r in rows.values() if r["original"] in english_f1}
        missing = [k for k in plant if k not in have]
        if missing:
            inf.add(archivo, "(archivo)", "AVISO", f"faltan {len(missing)} líneas que el juego tiene (se ven en inglés): "
                                                   f"python3 port/tools/tbo_strings.py {data.get('locale')} --out {archivo}")


def revisar_ui_json(archivo, data, opts, inf, fuentes, cuenta):
    if pathlib.Path(archivo).stat().st_size > 32 * 1024 * 1024:
        inf.add(archivo, "(archivo)", "ERROR", "pesa más de 32 MB: el juego no lo lee")
    if not cabecera(data, archivo, inf, True):
        return
    rows = filas(data, archivo, inf)
    groups = set()
    for key in rows:
        try:
            groups.add(ui_lines.id_split(key)[0])
        except ui_lines.Problema as p:
            inf.add(archivo, key, "ERROR", f"{p} (el juego rechaza el archivo entero)")
    if len(rows) > 65536 or len(groups) > 1024:
        inf.add(archivo, "(archivo)", "ERROR", "más de 65.536 líneas o 1.024 tablas: el juego no lo lee")
    if opts.ingles:
        ref = ui_lines.leer_json(opts.ingles).get("labels", {})
        extra = [k for k in rows if k not in ref]
        missing = [k for k in ref if k not in rows]
        for k in extra[:20]:
            inf.add(archivo, k, "ERROR", "id que el catálogo inglés no tiene (la tabla deja de reconocerse)")
        if missing:
            inf.add(archivo, "(archivo)", "ERROR", f"faltan {len(missing)} ids del catálogo inglés (sus tablas dejan de "
                                                   f"reconocerse), por ejemplo {', '.join(missing[:3])}")
        for k, r in rows.items():
            if k in ref and isinstance(ref[k], dict) and ref[k].get("original") != r["original"]:
                inf.add(archivo, k, "ERROR", "el inglés no es el del disco (la tabla deja de reconocerse)", r["original"])
    else:
        inf.items.append(f"{archivo}: (sin --ingles: no se compara con el catálogo inglés)")
    by_english = collections.defaultdict(lambda: collections.defaultdict(list))
    for key, row in rows.items():
        original, text = row["original"], row["text"]
        if "﻿" in original or "\x00" in original:
            inf.add(archivo, key, "ERROR", "el inglés tiene U+FEFF o U+0000 (el juego rechaza el archivo)")
        cuenta["total"] += 1
        by_english[original][text if text and text != original else ""].append(key)
    for original, texts in by_english.items():  # each distinct line checked once
        cuenta["distintas"] += 1
        done = {t: ids for t, ids in texts.items() if t}
        if done:
            cuenta["hechas"] += 1
        if len(done) > 1 or (done and "" in texts):
            some = "; ".join(f"{ids[0]}{' y otros ' + str(len(ids) - 1) if len(ids) > 1 else ''}: "
                             f"«{(t or '(en inglés)')[:30]}»" for t, ids in sorted(texts.items()))
            inf.add(archivo, sorted(texts.values())[0][0], "AVISO", f"la misma línea inglesa tiene traducciones distintas "
                                                                   f"en distintos ids ({some})", original)
        for text, ids in done.items():
            for nivel, motivo in revisar_linea(original, text, "window", "ui", None, opts, fuentes):
                inf.add(archivo, ids[0], nivel, motivo, original)


def revisar_csv(archivo, opts, inf, fuentes, cuenta):
    try:
        ui_lines.leer_traduccion(archivo)
    except ui_lines.Problema as p:
        for line in str(p).splitlines():
            inf.add(archivo, "(planilla)", "ERROR", line.replace(f"{archivo}: ", ""))
    try:
        _, rows = ui_lines.leer_csv(archivo)
    except ui_lines.Problema as p:
        return
    for n, row in enumerate(rows, 2):
        if row["clave"] == ui_lines.CONTROL:
            continue
        cuenta["distintas"] += 1
        try:
            original, text = ui_lines.desescapar(row["ingles"]), ui_lines.desescapar(row["traduccion"])
        except ui_lines.Problema:
            continue  # (already said)
        if not text or text == original:
            continue
        cuenta["hechas"] += 1
        for nivel, motivo in revisar_linea(original, text, "window", "ui", None, opts, fuentes):
            inf.add(archivo, f"fila {n} {row['clave']}", nivel, motivo, original)


def tipo(archivo, data):
    folder = pathlib.Path(archivo).resolve().parent.name
    if folder in ("port", "ui", "labels"):
        return folder
    keys = list(data.get("labels", {})) if isinstance(data.get("labels"), dict) else []
    if any(k.startswith(("tbo/", "f1/", "training/", "quit/", "net/")) for k in keys):
        return "port"
    return "ui" if keys and all(re.fullmatch(r".+/\d+", k) for k in keys) else "port"


def main(argv=None):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("archivos", nargs="+")
    ap.add_argument("--factor", type=float, default=1.4, help="aviso si un renglón es más largo que el inglés más de "
                                                                "estas veces (1,4)")
    ap.add_argument("--lineas-libres", action="store_true", help="otra cantidad de renglones es un aviso, no un error")
    ap.add_argument("--plantilla", help="para port/: el archivo de tbo_strings.py con las claves actuales del juego "
                                        "(por omisión se arma desde el código, si está)")
    ap.add_argument("--ingles", help="para ui/: el catálogo inglés gamedata/game-text/translations/ui/en.json")
    ap.add_argument("--fuentes", help="la carpeta de las fuentes (fonts.tsv): por omisión port/third_party/fonts")
    opts = ap.parse_args(argv)
    fuentes = Fuentes(opts.fuentes)
    inf = Informe()
    if fuentes.note:
        print(fuentes.note)
    resumen = []
    for archivo in opts.archivos:
        cuenta = collections.Counter()
        antes = (inf.errores, inf.avisos)
        try:
            if archivo.lower().endswith(".csv"):
                kind = "csv"
                revisar_csv(archivo, opts, inf, fuentes, cuenta)
            else:
                data = ui_lines.leer_json(archivo)
                if not isinstance(data, dict):
                    raise ui_lines.Problema(f"{archivo}: no es un catálogo (tiene que empezar con {{)")
                kind = tipo(archivo, data)
                if kind == "labels":
                    inf.items.append(f"{archivo}: labels/ (letras pintadas en imágenes) no se revisa: fuera del kit")
                    continue
                (revisar_port if kind == "port" else revisar_ui_json)(archivo, data, opts, inf, fuentes, cuenta)
        except ui_lines.Problema as p:
            inf.add(archivo, "(archivo)", "ERROR", str(p).replace(f"{archivo}: ", ""))
            kind = "?"
        except OSError as e:
            inf.add(archivo, "(archivo)", "ERROR", f"no se puede leer: {e.strerror}")
            kind = "?"
        n = cuenta["distintas"] or cuenta["total"]
        what = "líneas distintas" if cuenta["distintas"] else "líneas"
        resumen.append(f"{archivo} ({kind}): {n} {what}, {cuenta['hechas']} traducidas, {n - cuenta['hechas']} en inglés; "
                       f"{inf.errores - antes[0]} errores, {inf.avisos - antes[1]} avisos")
    for line in inf.items:
        print(line)
    for line in resumen:
        print(line)
    print(f"Resultado: {inf.errores} errores graves, {inf.avisos} avisos" +
          (" -> hay que corregir los errores" if inf.errores else " -> se puede probar en el juego"))
    return 1 if inf.errores else 0


if __name__ == "__main__":
    sys.exit(main())
