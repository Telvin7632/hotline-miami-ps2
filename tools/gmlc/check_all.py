#!/usr/bin/env python3
"""Розбір усього GML гри з build/extracted та інвентаризація.

    python3 -I tools/gmlc/check_all.py [--inventory build/gml_inventory.json] [-v]

Збирає код зі скриптів, дій подій об'єктів (kind=7) та коду створення кімнат/інстансів.
Друкує статистику помилок і (опційно) пише інвентар: виклики функцій (вбудовані/скрипти),
змінні, кількість рядкових літералів.
"""

import argparse
import collections
import json
import os
import sys

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)

from gmlc.lexer import LexError  # noqa: E402
from gmlc.parser import Node, ParseError, parse  # noqa: E402

EXTRACTED = os.path.join(ROOT, "build", "extracted")


def load_fragments(ex=EXTRACTED):
    """[(мітка, код)] для всього GML гри."""
    out = []
    with open(os.path.join(ex, "scripts.json"), encoding="utf-8") as f:
        scripts = json.load(f)
    for s in scripts:
        with open(os.path.join(ex, "scripts", s["file"]), encoding="utf-8") as f:
            out.append((f"script:{s['name']}", f.read()))
    with open(os.path.join(ex, "objects.json"), encoding="utf-8") as f:
        objects = json.load(f)
    for o in objects:
        for e in o["events"]:
            for n, a in enumerate(e["actions"]):
                if a["kind"] == 7 and a["args"]:
                    out.append((f"object:{o['name']}/{e['name']}#{n}", a["args"][0]))
    with open(os.path.join(ex, "rooms.json"), encoding="utf-8") as f:
        rooms_meta = json.load(f)["rooms"]
    for r in rooms_meta:
        with open(os.path.join(ex, "rooms", r["file"]), encoding="utf-8") as f:
            room = json.load(f)
        if room["creation_code"].strip():
            out.append((f"room:{r['name']}", room["creation_code"]))
        for i in room["instances"]:
            if i["creation_code"].strip():
                out.append((f"instance:{r['name']}#{i['id']}", i["creation_code"]))
    return out


def walk(node):
    if isinstance(node, Node):
        yield node
        for v in node.a.values():
            yield from walk(v)
    elif isinstance(node, list):
        for v in node:
            yield from walk(v)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--inventory")
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()

    frags = load_fragments()
    script_names = {lbl.split(":", 1)[1] for lbl, _ in frags if lbl.startswith("script:")}
    errors = collections.Counter()
    examples = {}
    calls, var_names, fields = collections.Counter(), collections.Counter(), collections.Counter()
    strings = 0
    ok = 0
    for label, code in frags:
        try:
            ast = parse(code)
        except (ParseError, LexError) as e:
            key = str(e).split(": ", 1)[-1]
            errors[key] += 1
            examples.setdefault(key, (label, str(e)))
            continue
        ok += 1
        for n in walk(ast):
            if n.kind == "call":
                calls[n.name] += 1
            elif n.kind == "var":
                var_names[n.name] += 1
            elif n.kind == "field":
                fields[n.name] += 1
            elif n.kind == "str":
                strings += 1
    total = len(frags)
    print(f"[gmlc] фрагментів {total}: розібрано {ok}, помилок {total - ok}")
    for msg, cnt in errors.most_common(25):
        lbl, full = examples[msg]
        print(f"  {cnt:5d} × {msg}   (напр. {lbl}: {full})")
    builtins = {k: v for k, v in calls.items() if k not in script_names}
    used_scripts = {k: v for k, v in calls.items() if k in script_names}
    print(f"  викликів функцій: {sum(calls.values())}; різних вбудованих: {len(builtins)}, "
          f"різних скриптів: {len(used_scripts)}; рядкових літералів: {strings}")
    if a.inventory:
        os.makedirs(os.path.dirname(os.path.abspath(a.inventory)), exist_ok=True)
        with open(a.inventory, "w", encoding="utf-8") as f:
            json.dump({"fragments": total, "parsed": ok,
                       "builtin_calls": dict(sorted(builtins.items(), key=lambda kv: -kv[1])),
                       "script_calls": dict(sorted(used_scripts.items(), key=lambda kv: -kv[1])),
                       "variables": dict(sorted(var_names.items(), key=lambda kv: -kv[1])),
                       "fields": dict(sorted(fields.items(), key=lambda kv: -kv[1])),
                       "string_literals": strings}, f, ensure_ascii=False, indent=1)
        print(f"  інвентар → {a.inventory}")
    sys.exit(0 if ok == total else 1)


if __name__ == "__main__":
    main()
