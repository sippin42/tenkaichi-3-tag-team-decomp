#!/usr/bin/env python3
"""Generates port/src/bt3_tags_table.c (the game's default award rules, gBt3TagRulesDefault) from port/tags/tt_tags.json
(a copy of bto-back/src/tagteam/data/tt_tags.json: the backend is the source of truth of the versioned rules).

Part G-T1 (decomp/tagteam_pc_port/TAGS_RECON.md). Deterministic: the same json gives the same bytes (LF line endings,
fixed formatting, the json's sha256 in the header). The rules are checked as tt-tags.ts validateTagRules does (the
checks that matter to the C table); an invalid file stops with the list of errors and writes nothing.

  python3 port/tools/gen_tags_table.py           # write port/src/bt3_tags_table.c
  python3 port/tools/gen_tags_table.py --check   # exit 1 when the committed file is not what the json gives
"""
import hashlib
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "port/tags/tt_tags.json"
OUT = ROOT / "port/src/bt3_tags_table.c"

SUMMARY_KEYS = {k: 1 for k in "hp hpm di hi ko rv kis kig bls kb b1 b2 ul tr fu sp kx gd ds vn th bs as air near".split()}
SUMMARY_KEYS.update({k: 2 for k in "do dm dk d2 du dx hl hh mc kd gg zc ev tb cw cl rm".split()})
SUMMARY_KEYS["k0"] = 2  # (rules v3: k0 comes in summary v2, as tt-tags.ts TAG_SUMMARY_KEYS)
DERIVED = ["won", "di_pm", "sup", "trfu", "do_top", "hi_top"]
OPS = {">=": "BT3_TAG_GE", "<=": "BT3_TAG_LE", "<": "BT3_TAG_LT"}
MAX_NEED = 3


def is_int(x):
    return isinstance(x, int) and not isinstance(x, bool) and abs(x) <= 2**53 - 1


def key_max(k):
    if k in ("won", "do_top", "hi_top"):
        return 1
    if k in ("near", "air", "di_pm"):
        return 1000
    return 1_000_000_000


def validate(r):
    errs = []
    known = {"_doc", "version", "baseSec", "minSec", "scaleFloorSec", "maxPerPlayer", "tags"}
    for k in r:
        if k not in known:
            errs.append(f"tags.{k}: unknown field")

    def rng(name, x, lo, hi):
        if not is_int(x) or x < lo or x > hi:
            errs.append(f"tags.{name}: integer {lo}..{hi}")
            return False
        return True

    if not is_int(r.get("version")) or r["version"] < 1:
        errs.append("tags.version: integer >= 1")
    if rng("baseSec", r.get("baseSec"), 30, 3600) and rng("minSec", r.get("minSec"), 0, r["baseSec"]):
        rng("scaleFloorSec", r.get("scaleFloorSec"), r["minSec"], r["baseSec"])
    rng("maxPerPlayer", r.get("maxPerPlayer"), 1, 5)
    tags = r.get("tags")
    if not isinstance(tags, list) or not 1 <= len(tags) <= 40:
        return errs + ["tags.tags: 1 to 40 tags"]
    ids, rar = set(), set()
    for i, t in enumerate(tags):
        at = f"tags.tags[{i}]"
        if not isinstance(t, dict):
            errs.append(f"{at}: an object")
            continue
        for k in t:
            if k not in ("id", "rarity", "need", "scale", "all", "show", "family"):
                errs.append(f"{at}.{k}: unknown field")
        if not isinstance(t.get("id"), str) or not re.fullmatch(r"[a-z][a-z0-9_]{1,23}", t["id"]):
            errs.append(f"{at}.id")
        elif t["id"] in ids:
            errs.append(f"{at}.id: repeated")
        else:
            ids.add(t["id"])
        if not is_int(t.get("rarity")) or not 1 <= t["rarity"] <= 10000:
            errs.append(f"{at}.rarity: 1..10000")
        elif t["rarity"] in rar:
            errs.append(f"{at}.rarity: repeated")
        else:
            rar.add(t["rarity"])
        if not is_int(t.get("need")) or not 1 <= t["need"] <= MAX_NEED:
            errs.append(f"{at}.need: 1..{MAX_NEED}")
        if not isinstance(t.get("scale"), bool):
            errs.append(f"{at}.scale: true or false")
        if not isinstance(t.get("show"), str) or (t["show"] not in SUMMARY_KEYS and t["show"] not in DERIVED):
            errs.append(f"{at}.show")
        fam = t.get("family")
        if fam is not None and (not isinstance(fam, str) or not re.fullmatch(r"[a-z][a-z0-9_]{0,23}", fam)):
            errs.append(f"{at}.family")
        conds = t.get("all")
        if not isinstance(conds, list) or not 1 <= len(conds) <= 4:
            errs.append(f"{at}.all: 1 to 4 conditions")
            continue
        for j, c in enumerate(conds):
            ct = f"{at}.all[{j}]"
            if not isinstance(c, list) or len(c) != 3:
                errs.append(f"{ct}: [key, op, number]")
                continue
            k, op, n = c
            if not isinstance(k, str) or (k not in SUMMARY_KEYS and k not in DERIVED):
                errs.append(f"{ct}: unknown key")
                continue
            if op not in OPS:
                errs.append(f"{ct}: operator")
            if not is_int(n) or n < 0 or n > key_max(k):
                errs.append(f"{ct}: integer 0..{key_max(k)}")
            need = SUMMARY_KEYS.get(k, 2 if k == "do_top" else 1)
            if is_int(t.get("need")) and need > t["need"]:
                errs.append(f"{ct}: key {k} needs need >= {need}")
    return errs


def cstr(s):
    return '"' + s + '"'  # (ids, keys and families are [a-z0-9_] only: validated)


def generate(raw):
    r = json.loads(raw.decode("utf-8"))
    errs = validate(r)
    if errs:
        sys.exit("gen_tags_table: port/tags/tt_tags.json is not valid:\n  " + "\n  ".join(errs))
    sha = hashlib.sha256(raw).hexdigest()
    out = [
        "/* GENERATED by port/tools/gen_tags_table.py from port/tags/tt_tags.json: do not edit (part G-T1).",
        f" * tt_tags.json sha256 {sha}, rules version {r['version']}, {len(r['tags'])} tags.",
        " * The json is a copy of bto-back/src/tagteam/data/tt_tags.json (the backend is the source of truth). */",
        '#include <stddef.h>',
        '#include "bt3_tags.h"',
        "",
        "const Bt3TagRules gBt3TagRulesDefault = {",
        f"    {r['version']}, {r['baseSec']}, {r['minSec']}, {r['scaleFloorSec']}, {r['maxPerPlayer']}, {len(r['tags'])},",
        "    {",
    ]
    for t in r["tags"]:
        conds = ", ".join("{%s, %s, %dLL}" % (cstr(k), OPS[op], n) for k, op, n in t["all"])
        fam = cstr(t["family"]) if t.get("family") is not None else "NULL"
        out.append("        {%s, %d, %d, %d, %d, {%s}, %s, %s}," % (cstr(t["id"]), t["rarity"], t["need"], 1 if t["scale"] else 0,
                                                              len(t["all"]), conds, cstr(t["show"]), fam))
    out += ["    }};", ""]
    return "\n".join(out).encode("ascii")


def main():
    # (line endings normalized to LF: a checkout with core.autocrlf gives CRLF files, the repo and bto-back hold LF; the
    # sha256 is the one of the LF bytes = the backend's file)
    data = generate(SRC.read_bytes().replace(b"\r\n", b"\n"))
    if "--check" in sys.argv[1:]:
        cur = OUT.read_bytes().replace(b"\r\n", b"\n") if OUT.exists() else b""
        if cur != data:
            sys.exit("gen_tags_table: port/src/bt3_tags_table.c is NOT what port/tags/tt_tags.json gives (run the script)")
        print("gen_tags_table: port/src/bt3_tags_table.c matches port/tags/tt_tags.json")
        return
    OUT.write_bytes(data)
    print(f"gen_tags_table: wrote {OUT.relative_to(ROOT)} ({len(data)} bytes)")


if __name__ == "__main__":
    main()
