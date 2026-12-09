#!/usr/bin/env python3
"""The translator kit (port/tools/tbo_strings.py, ui_lines.py, translation_check.py) on a small made-up catalog: no
disc data, no network, nothing outside a temporary folder.

    python3 -I port/tests/translations/test_kit.py

The round trip: the English disc catalog -> CSV -> a test "translation" -> translations/ui/xx.json -> the checker ->
the game's lookup. The lookup is checked twice: by a Python copy of the game's reader (always), and by the game's own C
code (port/tests/translations/reader.c with menu_translation.c / ui_text_translate.c) when a C compiler is there
(CC, else cc or gcc; skipped otherwise). The same for the port's own menus (translations/port/xx.json from
tbo_strings.py). Two runs give the same bytes.
"""
import csv
import importlib.util
import io
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
TOOLS = ROOT / "port/tools"


def load(name):
    spec = importlib.util.spec_from_file_location(name, TOOLS / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


ui_lines = load("ui_lines")
check = load("translation_check")
tbo = load("tbo_strings")

# The made-up disc text: tables (id prefix -> first line number, lines). Shared lines ("Yes", "", "Back"), the game's
# tags and its special symbol, line breaks, a "%" that is no format, a table that does not start at line 0 (as file 5).
DISC = {
    "pzs3us1/00005": (7, ["Yes", "No", "Continue Battle", "<PAD=○> Back", "", "Level 1"]),
    "pzs3us1/00448/0": (0, ["Yes", "No", "", "Story\nMode", "Android #16 ㌧", "Android #16 is 100% mechanical."]),
    "pzs3us1/00448/1": (0, ["Back", "Yes", "Press <PAD=×> to\nconfirm.", ""]),
    "pzs3us1/00560": (0, ["Kakarot! Fight me!\nNow!", "Wait...", "", "Yes"]),
}
UNTRANSLATED = {"No", "Wait..."}


def english_catalog():
    labels = {}
    for group, (first, lines) in DISC.items():
        for i, text in enumerate(lines):
            labels[f"{group}/{first + i}"] = {"original": text, "text": text}
    return {"schema_version": 1, "labels_version": 1, "translation_version": 1, "locale": "en", "name": "English",
            "source": "extracted USA game text, version 3", "labels_count": len(labels), "labels": labels}


def fake(text):
    """The test translation: every line changed and longer, its tags, symbols and line breaks kept."""
    return "Zq " + text if text else text


def run(tool, *args, cwd):
    return subprocess.run([sys.executable, "-I", str(TOOLS / tool), *map(str, args)], cwd=cwd, capture_output=True,
                          text=True, encoding="utf-8")


def rewrite_csv(src, dst, change):
    rows = list(csv.DictReader(io.StringIO(src.read_bytes().decode("utf-8-sig"), newline="")))
    rows = [r for r in (change(r) for r in rows) if r is not None]
    buf = io.StringIO()
    w = csv.DictWriter(buf, fieldnames=ui_lines.COLUMNS, lineterminator="\r\n")
    w.writeheader()
    w.writerows(rows)
    dst.write_bytes(b"\xef\xbb\xbf" + buf.getvalue().encode("utf-8"))


# ------------------------------------------------------------------------- a Python copy of the game's readers
def utf16(s):
    b = s.encode("utf-16-le")
    return [0xFEFF] + [int.from_bytes(b[i:i + 2], "little") for i in range(0, len(b), 2)] + [0]


M64 = (1 << 64) - 1


def hash_char(h, c):
    h = ((h ^ (c & 255)) * 1099511628211) & M64
    return ((h ^ (c >> 8)) * 1099511628211) & M64


def hash_line(h, units):
    for c in units:
        h = hash_char(h, c)
    return h


class GameUi:
    """ui_text_translate.c: UiText_Load + UiText_TranslateLine / UiText_TranslateString."""

    def __init__(self, path, locale):
        data = json.loads(pathlib.Path(path).read_text(encoding="utf-8"))
        assert data["schema_version"] == 1 and data["locale"] == locale
        self.groups = {}
        words = {}
        for id_, row in data["labels"].items():
            group, index = id_.rsplit("/", 1)
            orig = utf16(row["original"])
            tr = utf16(row["text"]) if row["text"] and row["text"] != row["original"] else None
            self.groups.setdefault(group, {})[int(index)] = (orig, tr)
            w = words.get(tuple(orig))
            if w is None:
                words[tuple(orig)] = [tr, False]
            elif (w[0] or orig) != (tr or orig):
                w[1] = True
        self.words = words
        self.hash = {}
        for group, rows in self.groups.items():
            count = max(rows) + 1
            h = hash_char(hash_char(1469598103934665603, count & 0xFFFF), count >> 16)
            for j in range(count):
                if j not in rows:
                    h = 0
                    break
                h = hash_line(h, rows[j][0])
            self.hash[group] = (count, h)

    def string(self, orig):
        w = self.words.get(tuple(orig))
        return w[0] if w and not w[1] and w[0] else orig

    def line(self, table, i):
        count = len(table)
        h = hash_char(hash_char(1469598103934665603, count & 0xFFFF), count >> 16)
        for s in table:
            h = hash_line(h, s)
        found = None
        for group, (gc, gh) in self.hash.items():
            row = self.groups[group].get(i)
            if gc != count or gh != h or row is None or row[0] != table[i]:
                continue
            text = row[1] or row[0]
            if found is not None and found != text:
                return table[i]
            found = text
        if found is not None:
            return found
        return self.string(table[i])


def game_port_lines(path, locale):
    """menu_translation.c tr_port_parse: {English or training id: translation} the menus will find."""
    data = json.loads(pathlib.Path(path).read_text(encoding="utf-8"))
    assert data["schema_version"] == 1 and data["locale"] == locale
    out = {}
    for id_, row in data["labels"].items():
        o, t = row["original"], row["text"]
        if not t or t == o or len(t.encode("utf-8")) >= 1024:
            continue
        if id_.startswith("training/"):
            out[id_] = t
        elif id_.startswith("tbo/") and check.c_slots_same(o, t):
            out[o] = t
        elif id_.startswith("f1/") and check.c_slots_same(o, t):  # (part idioma102: a table of their own)
            out["f1:" + o] = t
    return out


def table_of(group):
    """A disc table as the game has it: every line from 0 (the lines before the catalog's first are not in it)."""
    first, lines = DISC[group]
    return [f"(line {i} of the disc, not in the catalog)" for i in range(first)] + lines


def cc():
    for c in ([os.environ["CC"]] if os.environ.get("CC") else ["cc", "gcc"]):
        if shutil.which(c):
            return c
    return None


class Kit(unittest.TestCase):
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp(prefix="bt3-kit-"))
        self.data = self.tmp / "data"  # the catalogs (data); the tools run from self.work
        self.work = self.tmp / "work"
        self.data.mkdir()
        self.work.mkdir()
        self.en = self.data / "en.json"
        self.en.write_text(json.dumps(english_catalog(), ensure_ascii=False, indent=2), encoding="utf-8")

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def export(self, name="ui.csv", *extra):
        out = self.data / name
        r = run("ui_lines.py", "exportar", self.en, out, *extra, cwd=self.work)
        self.assertEqual(r.returncode, 0, r.stderr)
        return out

    def translate(self, csv_path, name="ui_xx.csv", change=None):
        out = self.data / name

        def fill(row):
            if row["clave"] != ui_lines.CONTROL:
                english = ui_lines.desescapar(row["ingles"])
                if english not in UNTRANSLATED:
                    row["traduccion"] = ui_lines.escapar(fake(english))
            return change(row) if change else row
        rewrite_csv(csv_path, out, fill)
        return out

    def import_(self, csv_path, out_name="xx.json", code="xx"):
        out = self.data / "ui" / out_name
        return run("ui_lines.py", "importar", csv_path, code, "--nombre", "Prueba", "--salida", out, cwd=self.work), out

    # ----------------------------------------------------------------------------------------------- disc text
    def test_export(self):
        a = self.export("a.csv")
        b = self.export("b.csv")
        self.assertEqual(a.read_bytes(), b.read_bytes(), "two exports differ")
        _, rows = ui_lines.leer_csv(a)
        lines = {r["original"] for r in english_catalog()["labels"].values()}
        self.assertEqual(len(rows), len(lines) + 1)  # + the control row
        yes = [r for r in rows if r["ingles"] == "Yes"][0]
        self.assertEqual(yes["usos"], "4")
        self.assertEqual(sorted(ui_lines.ids_expandir(yes["ids"])),
                         sorted(["pzs3us1/00005/7", "pzs3us1/00448/0/0", "pzs3us1/00448/1/1", "pzs3us1/00560/3"]))
        story = [r for r in rows if r["ingles"].startswith("Story")][0]
        self.assertEqual(story["ingles"], "Story\\nMode")  # one cell a line of the game

    def test_round_trip(self):
        csv_path = self.translate(self.export())
        r, out = self.import_(csv_path)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("0 errores graves", r.stdout)
        r2, out2 = self.import_(csv_path, "xx2.json")
        self.assertEqual(out.read_bytes(), out2.read_bytes(), "two imports differ")
        got = json.loads(out.read_text(encoding="utf-8"))
        en = english_catalog()["labels"]
        self.assertEqual(set(got["labels"]), set(en))  # every id, the empty lines too
        for id_, row in en.items():
            self.assertEqual(got["labels"][id_]["original"], row["original"])
            want = "" if row["original"] in UNTRANSLATED or not row["original"] else fake(row["original"])
            self.assertEqual(got["labels"][id_]["text"], want, id_)
        # the language list reads the first 4 KB up to "labels"
        head = out.read_bytes()[:4096]
        self.assertLess(head.find(b'"name"'), head.find(b'"labels"'))
        # the game's lookup (Python copy): every line of every table, as drawn
        game = GameUi(out, "xx")
        for group in DISC:
            table = [utf16(s) for s in table_of(group)]
            first, lines = DISC[group]
            for i, text in enumerate(lines):
                want = fake(text) if text and text not in UNTRANSLATED else text
                self.assertEqual(game.line(table, first + i), utf16(want), f"{group}/{first + i}")
        # the checker on the catalog, with the English one
        r = run("translation_check.py", out, "--ingles", self.en, cwd=self.work)
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_import_refuses_broken_sheets(self):
        base = self.translate(self.export())
        cases = {
            "english.csv": (lambda r: dict(r, ingles="Yess") if r["ingles"] == "Yes" else r, "la columna ingles cambió"),
            "deleted.csv": (lambda r: None if r["ingles"] == "Wait..." else r, "fila de control"),
            "ids.csv": (lambda r: dict(r, ids=r["ids"] + ",99") if r["ingles"] == "Yes" else r, "fila de control"),
            "escape.csv": (lambda r: dict(r, traduccion="Zq Story\\xMode") if r["ingles"].startswith("Story") else r,
                           "barra invertida"),
            "empty.csv": (lambda r: dict(r, traduccion="algo") if r["ingles"] == "" and r["clave"] != "#total" else r,
                          "tiene que quedar vacía"),
        }
        for name, (change, message) in cases.items():
            broken = self.data / name
            rewrite_csv(base, broken, change)
            r, out = self.import_(broken, name + ".json")
            self.assertEqual(r.returncode, 1, name)
            self.assertIn(message, r.stderr, name)
            self.assertFalse(out.exists(), name)
            c = run("translation_check.py", broken, cwd=self.work)
            self.assertEqual(c.returncode, 1, name)

    def test_checker_lines(self):
        def bad(row):
            english = ui_lines.desescapar(row["ingles"])
            change = {
                "<PAD=○> Back": "Volver",                             # lost the game's tag
                "Story\nMode": "Modo historia",                       # lost the line break
                "Android #16 ㌧": "Androide n.º 16",                   # lost the special symbol
                "Continue Battle": "Seguir 漢",                         # a letter the fonts lack
                "Level 1": "Nivel 1 €",                                # only the disc's lettering lacks €
                "Back": "Volver atrás, otra vez",                      # much longer
            }.get(english)
            if change is not None:
                row["traduccion"] = ui_lines.escapar(change)
            return row
        sheet = self.translate(self.export(), "bad.csv", bad)
        r = run("translation_check.py", sheet, cwd=self.work)
        self.assertEqual(r.returncode, 1, r.stdout)
        out = r.stdout
        self.assertRegex(out, r"bad\.csv: fila \d+ L[0-9a-f]{16}: ERROR: marcas del juego distintas del inglés: faltan <PAD=○>")
        self.assertIn("ERROR: saltos de línea (\\n): el inglés tiene 1, la traducción 0", out)
        self.assertIn("ERROR: los símbolos especiales del juego", out)
        self.assertIn("ERROR: la letra DejaVu Sans Condensed (la que usa el juego) no tiene «漢» (U+6F22)", out)
        self.assertIn("AVISO: con la letra Original (la letra del juego) no se ve «€» (U+20AC)", out)
        self.assertNotIn("«€» (U+20AC) (la que usa", out)
        self.assertIn("AVISO: renglón más largo que el inglés: 22 letras contra 4", out)
        loose = run("translation_check.py", sheet, "--factor", "9", "--lineas-libres", cwd=self.work)
        self.assertNotIn("renglón más largo", loose.stdout)
        self.assertIn("AVISO: saltos de línea", loose.stdout)

    def test_checker_files(self):
        ui = self.data / "ui"
        ui.mkdir()
        dup = ui / "es.json"
        dup.write_text('{"schema_version": 1, "locale": "es", "name": "Español", "labels": {'
                       '"a/0": {"original": "Yes", "text": "Sí"}, "a/0": {"original": "Yes", "text": "Sí"}}}', encoding="utf-8")
        wrong = ui / "fr.json"
        wrong.write_text('{"schema_version": 1, "locale": "es", "name": "Français", "labels": {'
                         '"a/0": {"original": "Yes", "text": "Oui"}, "a/1": {"original": "Yes", "text": "Ouais"},'
                         '"a/2": {"original": "No"}}}', encoding="utf-8")
        r = run("translation_check.py", dup, wrong, cwd=self.work)
        self.assertEqual(r.returncode, 1)
        self.assertIn("es.json: (archivo): ERROR: el id \"a/0\" está dos veces", r.stdout)
        self.assertIn("fr.json: locale: ERROR: tiene que ser \"fr\"", r.stdout)
        self.assertIn("fr.json: a/2: ERROR: le falta \"original\" o \"text\"", r.stdout)
        self.assertIn("AVISO: la misma línea inglesa tiene traducciones distintas", r.stdout)

    # ----------------------------------------------------------------------------------------------- port menus
    def test_port_template(self):
        t = tbo.template()
        by = {}
        for k, r in t.items():  # (the menus' line first: part idioma102's F1 lines can have the same English)
            by.setdefault(r["original"], (k, r))
        for line in ("Players vs COM", "Tag Team Options", "SELECT", "Press to join", "No limit",
                     "Every fighter for themselves:\na free-for-all of four!"):
            self.assertIn(line, by, line)
            self.assertTrue(by[line][0].startswith("tbo/"))
        for gone in ("mc_mode_1", "tt_mode0", "mc_ch_a_db_%d", "BT3_TEST_RANKS", "Select language", "Ranks (test)",
                     "training screen start", "Fast Dragon Dash"):
            self.assertNotIn(tbo.line_id(gone), t, gone)  # clips, settings, switches, the reader's, test screens, ids
        self.assertEqual(t["training/name_fast_dragon_dash"]["original"], "Fast Dragon Dash")  # (part entren15: the list is the 40)
        self.assertEqual(by["Player 0 joined!"][1].get("keep"), ["0"])
        self.assertNotIn("keep", by["Team full"][1])
        self.assertEqual(by["Every fighter for themselves:\na free-for-all of four!"][1]["draw"], "window_latin")
        # (part idioma102) the Tag Team menu's message window looks its lines up now (port_ttmenu.c PortTt_Say)
        self.assertNotIn("pending", by["Every option back to its first value."][1])
        self.assertNotIn("pending", by["You lead your team against the COM.|Friends join your team: START."][1])
        self.assertNotIn("pending", by["Players vs COM"][1])
        self.assertEqual(t["quit/confirm"]["draw"], "port")

    def test_port_round_trip(self):
        port = self.data / "port"
        out = port / "xx.json"
        r = run("tbo_strings.py", "xx", "--name", "Prueba", "--out", out, cwd=self.work)
        self.assertEqual(r.returncode, 0, r.stderr)
        first = out.read_bytes()
        run("tbo_strings.py", "xx", "--out", out, cwd=self.work)
        self.assertEqual(out.read_bytes(), first, "two runs differ")
        doc = json.loads(first)
        for row in doc["labels"].values():
            row["text"] = fake(row["original"]) if row["original"] != "Back" else row["original"]
        out.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        r = run("tbo_strings.py", "xx", "--out", out, cwd=self.work)  # brought up to date: translations kept
        kept = json.loads(out.read_text(encoding="utf-8"))
        self.assertEqual({k: r["text"] for k, r in kept["labels"].items()}, {k: r["text"] for k, r in doc["labels"].items()})
        self.assertEqual(kept["name"], "Prueba")
        c = run("translation_check.py", out, cwd=self.work)
        self.assertEqual(c.returncode, 0, c.stdout)
        lines = game_port_lines(out, "xx")
        for key, row in kept["labels"].items():
            if row["original"] == "Back":
                continue
            if key.startswith("tbo/"):
                self.assertEqual(lines.get(row["original"]), fake(row["original"]), key)
            elif key.startswith("training/"):
                self.assertEqual(lines.get(key), fake(row["original"]), key)
        # a lost %d: the checker says so, and the game refuses the line
        key = next(k for k, r in kept["labels"].items() if k.startswith("tbo/") and "%d" in r["original"])
        kept["labels"][key]["text"] = "Zq sin número"
        out.write_text(json.dumps(kept, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        c = run("translation_check.py", out, cwd=self.work)
        self.assertEqual(c.returncode, 1)
        self.assertIn(f"xx.json: {key}: ERROR: los %d / %s tienen que ser los del inglés", c.stdout)
        self.assertNotIn(kept["labels"][key]["original"], game_port_lines(out, "xx"))

    # ----------------------------------------------------------------------------------------------- the game's C code
    def test_game_reader(self):
        compiler = cc()
        if compiler is None:
            self.skipTest("no C compiler (CC, cc, gcc): the game's own reader is not built")
        exe = self.tmp / "reader"
        gs = ROOT / "port/src/gs"
        b = subprocess.run([compiler, "-std=gnu99", "-O1", f"-I{gs}", str(ROOT / "port/tests/translations/reader.c"),
                            str(gs / "menu_translation.c"), str(gs / "ui_text_translate.c"), "-lpthread", "-o", str(exe)],
                           capture_output=True, text=True)
        self.assertEqual(b.returncode, 0, b.stderr)
        text = self.data / "game-text"
        for kind in ("labels", "ui", "port"):
            (text / "translations" / kind).mkdir(parents=True)
        shutil.copy(ROOT / "port/translations/labels/en.json", text / "translations/labels/en.json")
        shutil.copy(ROOT / "port/translations/port/en.json", text / "translations/port/en.json")
        r, ui = self.import_(self.translate(self.export()))
        shutil.copy(ui, text / "translations/ui/xx.json")
        port = text / "translations/port/xx.json"
        run("tbo_strings.py", "xx", "--name", "Prueba", "--out", port, cwd=self.work)
        doc = json.loads(port.read_text(encoding="utf-8"))
        for key, row in doc["labels"].items():
            row["text"] = fake(row["original"])
        port.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        queries, want = [], []
        for group in DISC:
            table = table_of(group)
            queries.append(f"U {len(table)}")
            queries += [s.encode("utf-8").hex() for s in table]
            first, lines = DISC[group]
            for i, s in enumerate(lines):
                queries.append(f"L {first + i}")
                want.append(fake(s) if s and s not in UNTRANSLATED else s)
        for key, row in doc["labels"].items():
            if key.startswith("tbo/"):
                queries.append("P " + row["original"].encode("utf-8").hex())
            elif key.startswith("f1/"):  # (part idioma102) the settings window's lines: MenuTranslation_F1
                queries.append("S " + row["original"].encode("utf-8").hex())
            elif key.startswith("training/"):
                queries.append("P " + key.encode("utf-8").hex())
            else:
                queries.append("F " + key)
            want.append(fake(row["original"]))
        qfile = self.data / "queries.txt"
        qfile.write_text("\n".join(queries) + "\n", encoding="utf-8")
        g = subprocess.run([str(exe), str(text), "xx", str(qfile)], capture_output=True, text=True, cwd=self.work)
        self.assertEqual(g.returncode, 0, g.stderr)
        got = [bytes.fromhex(x).decode("utf-8") if x != "-" else None for x in g.stdout.splitlines()]
        self.assertEqual(len(got), len(want))
        self.assertEqual(got, want)

    def test_first_language_fonts(self):
        """(part idioma102) a new install whose system is Spanish ends with the settings and fonts of Spanish chosen
        by hand, without the language list (port/tests/translations/lang_default.c, menu_translation.c as it is)."""
        compiler = cc()
        if compiler is None:
            self.skipTest("no C compiler (CC, cc, gcc)")
        exe = self.tmp / "lang_default"
        gs = ROOT / "port/src/gs"
        b = subprocess.run([compiler, "-std=gnu99", "-O1", f"-I{gs}", str(ROOT / "port/tests/translations/lang_default.c"),
                            str(gs / "menu_translation.c"), str(gs / "ui_text_translate.c"), "-lpthread", "-o", str(exe)],
                           capture_output=True, text=True)
        self.assertEqual(b.returncode, 0, b.stderr)
        for case in range(3):
            g = subprocess.run([str(exe), str(case)], capture_output=True, text=True, cwd=self.work)
            self.assertEqual(g.returncode, 0, g.stdout + g.stderr)
            self.assertTrue(g.stdout.startswith("PASS"), g.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
