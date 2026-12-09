#!/usr/bin/env python3
"""Makes (or brings up to date) the translation file of the port's own menus for translators.

Usage:
    python3 port/tools/tbo_strings.py <locale> [--out FILE] [--name NAME] [--order N] [--bt4]

Collects the English lines of the port's own screens into translations/port/<locale>.json's shape: one entry per
line, "original" the English, "text" what is shown in that language. A new entry's text is its English, as a
placeholder: a line left as its English is shown in English (that is the "not translated yet" mark). When FILE
exists already, the lines it has translated are kept, so the tool can be run again after the menus change (lines no
longer in the menus are dropped; new ones come in English).

Where the lines come from (part kit; the game looks every one of them up by its English text, "tbo/<hash>" ids,
except the fixed ids and the training menu's "training/<key>" ids, which come from port/translations/port/en.json):
  - src/menu/port_tbo.c, port/src/spec_menu.c   the online menus (Tenkaichi Budokai Online) and a spectator's menu
  - src/menu/online_menu.c, online_mm.c          the online menu (Dragon Online, parts R2 / R6; R4: Quick Match, Ranked)
  - src/menu/port_shop.c                         its Shop, Inventory and Customize pages (parts G1-G3)
  - src/menu/port_ttmenu.c                       the Tag Team menu (its rows, options, prompts, the join notices)
  - src/menu/menu_a.c                            the main menu's Tag Team item: its four lines in the message window
  - src/menu/port_trainmenu.c                    the training menu (its lines are the "training/<key>" ids)
  - src/battle/port_trainpage.c                  the technique page of the training menu
  - src/menu/port_screen.c, port_language.c      the PC screens' frame and the language screen (test screens and the
                                                 screen reader's lines are left out: the reader has its own files)
  - port/src/gs/ui.cpp, mods_ui.cpp, gs_input.c  (part idioma102) the settings window, F1 ("f1/<hash>" ids, looked up by
                                                 their English, a table of their own): the lines marked T / TL / N_
Strings that are not shown are left out: settings' and clips' names (the arguments of Ps_CopyRaw, which never
translates; except the Tag Team join notice, which is translated where it is drawn), file names, logs.

Each entry may carry, besides "original" / "text" (the only keys the game reads):
  "note"     where the line is shown, for the translator;
  "draw"     which letters draw it, for port/tools/translation_check.py: "menu" (the Menu font), "window" (the game's
             message window / text font), "window_latin" (the message window, accents up to U+07FF only),
             "port" (the port's own messages);
  "keep"     pieces the translation must keep as they are (the join notice's "0", the player's number);
  "pending"  set when the game does not look the line up yet (it stays English whatever the file says).

What a translator has to keep: %d, %02d, %% and the like (the numbers the game puts in; in the same order) and
{name} (moved anywhere in the line). A translation without them is not used; the game says so on its console.
port/tools/translation_check.py checks a file (docs/port/como_agregar_un_idioma.md).

The game reads the file from translations/port/<locale>.json beside the program, for the language chosen in the
first-run language screen or F1 (docs/port/translations.md).
"""
import argparse
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]

# Calls whose strings are not shown: settings' names, file names, comparisons, logs, test switches; the screen
# reader's own lines (PortA11y_Say: a11y_<code>.txt, not this file); Ps_CopyRaw (never translated: clips' and
# settings' names; see RAW_SHOWN for the one exception).
NOT_SHOWN = {"Port_Setting", "Port_SettingSave", "Port_SettingText", "Port_SettingTextSave", "strncmp", "strcmp",
             "getenv", "fopen", "fprintf", "printf", "Port_LagMark", "SDL_SetClipboardText", "Ps_CopyRaw",
             "Port_ViewEnv", "Port_HeapCheck", "PortA11y_Say",
             "Port_OnlineProfile_TestSay"}  # (part R6: the online menu's test lines, never shown)
# Ps_CopyRaw into these buffers IS shown, translated where it is drawn (port_ttmenu.c PortTt_JoinShown: the line with
# 0 in the player's number's place is looked up, and the number put in place of its first 0).
RAW_SHOWN = {"sTtJoinText": ("the notice when a player joins or leaves the Tag Team team select (the first 0 is "
                             "replaced by the player's number: keep one 0)", ["0"])}
# Tables whose strings are not words.
NOT_SHOWN_TABLES = {"sTbKeys", "sTbNameKeys", "sTbAddrKeys", "sTbRegionArea", "kOmKeys", "kLbKeys"}  # (part R6: kOmKeys, the Invite keyboard's rows; part Lobby: kLbKeys, the lobby code's)
# Where a line is shown, for the translator's note (the function it is in).
NOTES = {
    "Tb_Help": "talk box at the foot of the screen (two lines at most)",
    "Tb_Note": "message on the search screen",
    "Tb_DrawHub": "main list of the online menu",
    "Tb_Fighter": "a fighter's name",
    "Tb_Speak": "read aloud by the screen reader (a piece may be joined to a name or a code after it)",
    "PortTbo_SparSign": "sign shown during Train While Waiting's sparring fight",
    "Tb_DrawLobbyText": "the lobby's page (its places, code, rules and buttons)",
    "Tb_DrawLobbyWin": "a window over the lobby's page",
    "Tb_LobbyActName": "a button of the lobby's page",
    "Tb_LobbyPopItem": "a choice in a window over the lobby's page",
    "Tb_LobbyLine": "a line of what happened in the lobby (shown in the talk box)",
    "Tb_SpecLine": "the line over a match being watched (spectator)",
    "Tb_DrawBracketText": "the tournament's bracket page (its boxes, labels and buttons)",
    "Tb_BracketActName": "a button of the tournament's bracket page",
    "Tb_BracketHelp": "talk box on the tournament's bracket page (%s: a player's name; keep it)",
    "Tb_BracketStart": "message on the tournament's bracket page",
    "Tb_LobbyStart": "message on the lobby's page",
    "item_line": "an item of a spectator's own pause menu, or of a player's own pause menu in an online fight of 4 (the battle's pause menu box)",
    "leave_name": "an item of a spectator's own pause menu (the battle's pause menu box)",
    "view_name": "a spectator's view of the match, in its pause menu (after \"View: \")",
    # (part kit) the Tag Team menu
    "PortTt_OptValue": "a value of the Tag Team options (On / Off, a time)",
    "PortTt_TitleOver": "the Tag Team menu's title",
    "PortTt_Options": "the Tag Team options screen (its title and buttons)",
    "PortTt_TeamOverlay": "the Tag Team team select: the prompt to join with START",
    "PortTt_SelViewHint": "the character select's prompt to change the view (the SELECT button)",
    "TpPage_Draw": "a button or a line of the training technique page",
}
TABLE_NOTES = {
    "sTbNames": NOTES["Tb_Fighter"], "sTbHubName": "main list of the online menu",
    "sTbLobbyLines": "a line of the lobby: what happened, or why it closed (talk box or a window)",
    "sTbLobbyNamed": "a line of the lobby with a player's name in it (%s: the name; keep it)",
    "sTbBattleName": "a battle type (the lobby's rules)", "sTbRuleName": "a rule of the lobby",
    "sTbViewName": "a spectator's view of the match",
    "sTbHubSay": "talk box at the foot of the screen (two lines at most), for the main list's entries",
    "sTbTime": "a time limit's name",
    "sTbRoundName": "a round of a tournament, after \"Next: A vs B\" in brackets",
    # (part kit)
    "kTtModes": "a mode of the Tag Team menu (a row)",
    "kTtOptLabel": "an option of the Tag Team options screen",
    "kTtPlateSay": "the Tag Team menu's message window ('|' = a new line in the window)",
    "kTtOptSay": "the Tag Team options' message window ('|' = a new line in the window)",
    "kPortTtSay": "the main menu's message window while \"Tag Team\" is chosen (one of four lines shown in turn; \\n = a new line; at most 157 letters)",
    "kTpIcons": "a pad button's name on the training technique page (shown only when the font has no picture of the button)",
}
PENDING_STEP3 = "not looked up by the game yet: it stays English (translation plan step 3, TRANSLATION_RECON.md)"


def source(path, area, **rules):
    return dict(path=path, area=area, **rules)


# Where the port's own lines are. Rules: skip_tables (lines that are not this file's: the training menu's lines are
# the catalog's "training/<key>" ids), skip_functions (test screens), draw (which letters draw a line, by default
# "menu"), draw_tables, pending_* (lines the game does not look up yet: a whole file, tables, a field of a table's
# rows, an assignment to a variable that ends in the message window), raw_shown (this file's buffers whose Ps_CopyRaw
# lines ARE shown, translated whole where drawn).
SOURCES = [
    source("src/menu/port_tbo.c", "a table of the online menu"),
    source("port/src/spec_menu.c", "a table of the online menu"),
    # (part R2: the online menu; its titles and the top right's line are Ps_CopyRaw'd into these buffers and translated
    # whole where they are drawn)
    # (integration 9 / part R4: "u" too, the Invite page's "Your group")
    source("src/menu/online_menu.c", "the online menu (Dragon Online)", raw_shown={"title", "t", "out", "u"}),
    # (part R4: Quick Match / Ranked, the search, Match found; a part of online_menu.c in a file of its own)
    source("src/menu/online_mm.c", "the online menu (Dragon Online): Quick Match and Ranked", raw_shown={"t", "out"}),
    # (part Lobby: its Lobby page, a file of its own that online_menu.c includes)
    source("src/menu/online_lobby.c", "the online menu's Lobby (Dragon Online)", raw_shown={"t", "out", "text"}),
    # (part friends: Friends, the friend request's notice, the lobby's "invite a friend"; a part of online_menu.c)
    source("src/menu/online_friends.c", "the online menu's Friends (Dragon Online)", raw_shown={"t", "out", "title", "u"}),
    # (parts G1-G3: the online menu's Shop, Inventory and Customize pages; the title is Ps_CopyRaw'd into out)
    source("src/menu/port_shop.c", "the online menu's shop (Shop, Inventory, Customize)", raw_shown={"out"}),
    # (part menus12: Ranked > Ranking, Ranked > Rules, the first page's Top 10; a part of online_menu.c)
    source("src/menu/online_rank.c", "the online menu's Ranking, ranked Rules and Top 10 (Dragon Online)", raw_shown={"out"}),
    # (part menus12: Profile with an account, editable; a part of online_menu.c)
    source("src/menu/online_prof.c", "the online menu's Profile (Dragon Online)", raw_shown={"out", "u", "title"}),
    # (part sorteo15: the weekly draw: the top row's number, its help (R2), the last draw's notice; a part of online_menu.c)
    source("src/menu/online_raffle.c", "the online menu's weekly draw (Dragon Online)", raw_shown={"out", "t"}),
    # (part idioma102) its message window's lines are looked up too now (PortTt_Say): none "pending" any more
    source("src/menu/port_ttmenu.c", "the Tag Team menu", draw_tables={"kTtPlateSay": "window", "kTtOptSay": "window"}),
    source("src/menu/menu_a.c", "the main menu", draw_tables={"kPortTtSay": "window_latin"}),
    source("src/menu/port_trainmenu.c", "the training menu", skip_tables={"kTrnText"}),
    source("src/battle/port_trainpage.c", "the training technique page", pending_all=True, pending_draw="window"),
    source("src/menu/port_screen.c", "the PC screens", skip_functions={"PsRanks_TestRun"}),
    source("src/menu/port_language.c", "the language screen"),
    # (part menus12) the character select's banner of a lobby fight (Port_TrLine in TeamSel_PortMapDraw): only this line
    # of the select's big file (the others stay English for now; Spanish of 60 bytes at most or the English is shown)
    source("src/menu/menu_e_b.c", "the character select, after a lobby fight's pause menu",
           only_texts={"%s took everybody to the character select"}),
]
# Not words: the name keypad's case key (its rows are the table sTbKeys).
NOT_WORDS = re.compile(r"Aa")
# A number the game puts in: %d, %s... (not "100% Power")
SLOT = re.compile(r"%[-+#0-9.]*l?[dsuxXf]")
# Which letters draw a line, the strictest first (a line drawn in two places gets the stricter one).
DRAW_ORDER = ["window_latin", "window", "port", "menu"]


def strip_comments(src):
    """The source with its comments and preprocessor lines blanked out (same length, so positions stay)."""
    out = []
    i, n = 0, len(src)
    while i < n:
        if src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", src[i:j]))
            i = j
        elif src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif src[i] == '"':
            j = i + 1
            while j < n and src[j] != '"':
                j += 2 if src[j] == "\\" else 1
            out.append(src[i:j + 1])
            i = j + 1
        elif src[i] == "'":
            j = i + 1
            while j < n and src[j] != "'":
                j += 2 if src[j] == "\\" else 1
            out.append(" " * (j + 1 - i))
            i = j + 1
        else:
            out.append(src[i])
            i += 1
    text = "".join(out)
    return re.sub(r"(?m)^[ \t]*#.*$", lambda m: " " * len(m.group(0)), text)


def c_unescape(s):
    return re.sub(r'\\(x[0-9a-fA-F]{2}|.)', lambda m: {"n": "\n", "t": "\t", '"': '"', "\\": "\\", "'": "'"}.get(
        m.group(1), chr(int(m.group(1)[1:], 16)) if m.group(1)[0] == "x" else m.group(1)), s)


def function_spans(src):
    """(start, end, name) of each function's body, by its braces (src without comments; strings have no braces
    that matter here: a brace in a string would be counted, and the menu's strings have none)."""
    spans = []
    for m in re.finditer(r"(?m)^[A-Za-z][\w \*]*?\b(\w+)\([^;{]*\)\s*\{", src):
        depth, i = 1, m.end()
        while i < len(src) and depth:
            depth += {"{": 1, "}": -1}.get(src[i], 0)
            i += 1
        spans.append((m.end(), i, m.group(1)))
    return spans


def enclosing_function(spans, pos):
    """The function `pos` is in, or None in a table outside any."""
    for start, end, name in spans:
        if start <= pos < end:
            return name
    return None


def field_index(src, pos):
    """Which field of the innermost { ... } initializer the string at `pos` is (0 the first), or -1 outside one."""
    depth, i = 0, pos - 1
    while i >= 0:  # back to the unclosed brace (strings before pos may hold braces: none in these tables)
        c = src[i]
        if c == "}":
            depth += 1
        elif c == "{":
            if depth == 0:
                break
            depth -= 1
        i -= 1
    if i < 0:
        return -1
    field, j, depth = 0, i + 1, 0
    while j < pos:
        c = src[j]
        if c == '"':  # skip a string (its commas are not fields)
            j += 1
            while j < pos and src[j] != '"':
                j += 2 if src[j] == "\\" else 1
        elif c in "{(":
            depth += 1
        elif c in "})":
            depth -= 1
        elif c == "," and depth == 0:
            field += 1
        j += 1
    return field


def collect(path, bt4=False, rules=None):
    """The shown lines of a source: (text, note, extra) with extra = {"draw": ..., "keep": [...], "pending": ...}."""
    rules = rules or {}
    raw = path.read_text(encoding="utf-8")
    src = strip_comments(raw)
    spans = function_spans(src)
    lines = []
    # adjacent literals ("a" "b") are one string
    for m in re.finditer(r'"((?:[^"\\\n]|\\.)*)"(?:\s*"((?:[^"\\\n]|\\.)*)")*', src):
        whole = "".join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', m.group(0)))
        text = c_unescape(whole)
        if not re.search(r"[A-Za-z]{2}", text):
            continue
        if "only_texts" in rules and text not in rules["only_texts"]:  # (part menus12: one line of a big file)
            continue
        if re.fullmatch(r"[a-z0-9_./]+", text) or NOT_WORDS.fullmatch(text):  # a setting's or a file's name
            continue
        if re.fullmatch(r"[A-Za-z0-9_./%]+", text) and "_" in text:  # a clip's name ("mc_ch_a_db_%d"), a switch's
            continue
        before = src[max(0, m.start() - 300):m.start()]
        call = re.findall(r"(\w+)\s*\((?![^()]*\))", before)
        extra = {"draw": rules.get("draw", "menu")}
        if call and call[-1] in NOT_SHOWN:
            target = re.search(r"Ps_CopyRaw\s*\(\s*(\w+)\s*,[^;]*$", before) if call[-1] == "Ps_CopyRaw" else None
            if target is not None and target.group(1) in rules.get("raw_shown", ()):
                note = None  # (a buffer of this file drawn whole, translated as drawn: integration 8, part R2's lines)
            elif target is None or target.group(1) not in RAW_SHOWN:
                continue
            else:
                note, keep = RAW_SHOWN[target.group(1)]
                if any(k not in text for k in keep):  # ("Team full": no number in it)
                    note = note.split(" (")[0]
                else:
                    extra["keep"] = keep
        else:
            note = None
        table = re.findall(r"(\w+)\s*\[[^\]]*\]\s*(?:\[[^\]]*\]\s*)*=\s*\{[^;]*$", before)
        if table and table[-1] in NOT_SHOWN_TABLES:
            continue
        where = enclosing_function(spans, m.start())
        if where in rules.get("skip_functions", ()):
            continue
        table_name = ""
        if where is None:  # in a table outside the functions: which one
            tables = re.findall(r"(\w+)\s*(?:\[[^\]]*\]\s*)+=\s*\{", src[:m.start()])
            table_name = tables[-1] if tables else ""
            if table_name in NOT_SHOWN_TABLES or (bt4 and table_name == "sTbNames"):
                continue  # (BT4's fighters are named in tbo/fighters.txt, not by the original's table)
            if table_name in rules.get("skip_tables", ()):
                continue
        if note is None:
            note = NOTES.get(where, f"in {where}" if where else rules.get("area", "a table of the online menu"))
            if where is None:
                note = TABLE_NOTES.get(table_name, note)
        if table_name in rules.get("draw_tables", {}):
            extra["draw"] = rules["draw_tables"][table_name]
        pending = rules.get("pending_all") or table_name in rules.get("pending_tables", ()) or (
            table_name in rules.get("pending_fields", {}) and field_index(src, m.start()) == rules["pending_fields"][table_name]) or (
            any(re.search(r"\b%s\s*=[^;=]*$" % v, before) for v in rules.get("pending_assign", ())))
        if pending:
            extra["pending"] = PENDING_STEP3
            extra["draw"] = rules.get("pending_draw", extra["draw"])
            if table_name == "kTtModes":
                note = "the Tag Team menu's message window, for a mode ('|' = a new line in the window)"
            elif where is not None and table_name == "" and "pending_assign" in rules and note.startswith("in "):
                note = "the Tag Team menu's message window"
        if SLOT.search(text):
            note += "; keep the %d / %02d parts, in this order (and %% for a % sign)"
        lines.append((text, note, extra))
    return lines


def line_id(text, prefix="tbo/"):
    h = 2166136261
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return f"{prefix}{h:08x}"


# (part idioma102) The settings window (F1) and its tabs: the lines in T("..."), TL("...") (a widget's label: its
# "##id" part is not shown, so not translated) and N_("...") (a table's line, translated where it is shown); "f1/<hash>"
# ids, looked up by their English (menu_translation.c MenuTranslation_F1). The Lab panel (Ctrl+Shift+F1) and the debug
# lines are not marked, so not collected.
F1_SOURCES = ["port/src/gs/ui.cpp", "port/src/gs/mods_ui.cpp", "port/src/gs/gs_input.c"]
F1_NOTE = "the settings window (F1)"


def f1_lines():
    """The settings window's lines, in the order of their sources: [(text, note)]."""
    out, seen = [], set()
    for rel in F1_SOURCES:
        src = strip_comments((ROOT / rel).read_text(encoding="utf-8"))
        for m in re.finditer(r'(?<![\w])(T|TL|N_)\(\s*((?:"(?:[^"\\\n]|\\.)*"\s*)+)\)', src):
            text = c_unescape("".join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', m.group(2))))
            if m.group(1) == "TL" and "##" in text:
                text = text[:text.index("##")]
            if not re.search(r"[A-Za-z]{2}", text) or text in seen:
                continue
            seen.add(text)
            note = F1_NOTE
            if SLOT.search(text):
                note += "; keep the %d / %s parts, in this order (and %% for a % sign)"
            elif "%%" in text:
                note += "; keep %% as it is (it shows one % sign)"
            out.append((text, note))
    return out


def training_lines():
    """The training menu's lines as its source has them (src/menu/port_trainmenu.c kTrnText): {key: English}."""
    src = (ROOT / "src/menu/port_trainmenu.c").read_text(encoding="utf-8")
    return {k: c_unescape(v) for k, v in re.findall(r'\{\s*TRN_TX_\w+\s*,\s*"(\w+)"\s*,\s*"((?:[^"\\\n]|\\.)*)"\s*\}', src)}


def stricter(a, b):
    return a if DRAW_ORDER.index(a) <= DRAW_ORDER.index(b) else b


def template(bt4=False, warn=None):
    """Every entry of the port's file, in English: {id: {"original", "note", "draw", ...}} (no "text")."""
    labels = {}
    en = json.loads((ROOT / "port/translations/port/en.json").read_text(encoding="utf-8"))
    training = training_lines()
    for key, row in en["labels"].items():
        if key.startswith("training/"):  # (part 227: Ultimate Training > Square, src/menu/port_trainmenu.c)
            if warn is not None and training.get(key[9:]) != row["original"]:
                warn(f"{key}: port/translations/port/en.json has \"{row['original']}\", port_trainmenu.c "
                     f"\"{training.get(key[9:])}\" (the game shows the source's English)")
            labels[key] = {"original": row["original"], "note": "the training menu ('|' = a new line in the message window)",
                           "draw": "window"}
        else:
            labels[key] = {"original": row["original"], "note": "shown by the PC port", "draw": "port"}
    if warn is not None:
        for key in sorted(set(training) - {k[9:] for k in en["labels"] if k.startswith("training/")}):
            warn(f"training/{key}: in port_trainmenu.c but not in port/translations/port/en.json")
    seen = {}
    for rules in SOURCES:
        for text, note, extra in collect(ROOT / rules["path"], bt4, rules):
            key = line_id(text)
            if key in seen:  # one line drawn in two places: looked up if either looks it up, the stricter letters
                row = labels[key]
                row["draw"] = stricter(row["draw"], extra["draw"])
                if "pending" in row and "pending" not in extra:
                    del row["pending"]
                    row["note"] = note
                for k in extra.get("keep", []):
                    row.setdefault("keep", [])
                    if k not in row["keep"]:
                        row["keep"].append(k)
                continue
            seen[key] = text
            row = {"original": text, "note": note, "draw": extra["draw"]}
            if extra.get("keep"):
                row["keep"] = list(extra["keep"])
            if extra.get("pending"):
                row["pending"] = extra["pending"]
            labels[key] = row
    for text, note in f1_lines():  # (part idioma102)
        labels[line_id(text, "f1/")] = {"original": text, "note": note, "draw": "port"}
    return labels


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("locale", help="the language's code: es, de, fr, it, pt-BR...")
    ap.add_argument("--out", help="the file to make or bring up to date (default: translations/port/<locale>.json here)")
    ap.add_argument("--name", help="the language's own name, as the language screen shows it (Español...)")
    ap.add_argument("--order", type=int, help="its place in the language lists (smaller first; English is 1; default: "
                                               "the file's own, else 2)")
    ap.add_argument("--bt4", action="store_true", help="for the mod Budokai Tenkaichi 4: without the original's fighter names")
    a = ap.parse_args()
    out = pathlib.Path(a.out or f"translations/port/{a.locale}.json")

    old = {}
    old_id = {}  # (part 227) the training menu's lines are kept by their id: two may share an English line ("Back")
    order = None
    if out.exists():
        data = json.loads(out.read_text(encoding="utf-8"))
        for key, row in data.get("labels", {}).items():
            if row.get("text") and row.get("text") != row.get("original"):
                old[row["original"]] = row["text"]
                old_id[key] = row["text"]
        a.name = a.name or data.get("name")
        order = data.get("order") if isinstance(data.get("order"), int) else None

    labels = {}
    for key, row in template(a.bt4, warn=lambda s: print("warning: " + s, file=sys.stderr)).items():
        text = old_id.get(key, row["original"]) if key.startswith("training/") else old.get(row["original"], row["original"])
        entry = {"original": row["original"], "text": text, "note": row["note"], "draw": row["draw"]}
        for k in ("keep", "pending"):
            if k in row:
                entry[k] = row[k]
        labels[key] = entry

    doc = {"schema_version": 1, "labels_version": 1, "translation_version": 1, "labels_count": len(labels),
           "locale": a.locale, "name": a.name or a.locale, "order": a.order if a.order is not None else order or 2,
           "labels": labels}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes((json.dumps(doc, ensure_ascii=False, indent=2) + "\n").encode("utf-8"))
    done = sum(1 for r in labels.values() if r["text"] != r["original"])
    pending = sum(1 for r in labels.values() if "pending" in r)
    print(f"{out}: {len(labels)} lines, {done} translated, {len(labels) - done} still in English"
          + (f" ({pending} not looked up by the game yet: \"pending\")" if pending else ""))


if __name__ == "__main__":
    main()
