#!/usr/bin/env python3
"""Семантичний аналіз GML усієї гри: класифікація кожного ідентифікатора.

    python3 -I tools/gmlc/resolve.py [-o build/gml_symbols.json]

Категорії звертань до імен:
  resource:<тип>   — ім'я ресурсу (об'єкт, спрайт, звук, кімната, фон, шрифт, скрипт, таймлайн)
  const            — вбудована константа (gm7_builtins.CONSTANTS)
  builtin_inst     — вбудована змінна інстанса (x, image_index, ...)
  builtin_global   — вбудована глобальна змінна (room, view_xview, ...)
  local            — оголошена через var у цьому фрагменті
  globalvar        — оголошена через globalvar (будь-де в грі)
  user_inst        — змінна інстанса гри
Окремо: поля через крапку (`obj.x`, `other.foo`, `global.bar`).

Перевірка: змінні інстанса, які лише читаються і ніде не присвоюються, — кандидати на пропущені
вбудовані імена або на звертання, яке в оригіналі дає помилку виконання.
"""

import argparse
import collections
import json
import os
import sys

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)

from gmlc.check_all import EXTRACTED, load_fragments, walk  # noqa: E402
from gmlc.gm7_builtins import CONSTANTS, GLOBAL_VARS, INSTANCE_VARS  # noqa: E402
from gmlc.parser import parse  # noqa: E402

RESOURCE_KINDS = ("objects", "sprites", "sounds", "rooms", "backgrounds", "fonts", "scripts", "timelines", "paths")


def load_resources():
    with open(os.path.join(EXTRACTED, "ids.json"), encoding="utf-8") as f:
        ids = json.load(f)
    res = {}
    for kind in RESOURCE_KINDS:
        for idx, name in enumerate(ids[kind]):
            if name:
                res.setdefault(name, (kind, idx))
    return res


def analyze():
    res = load_resources()
    frags = load_fragments()
    globalvars = set()
    asts = []
    for label, code in frags:
        ast = parse(code)
        asts.append((label, ast))
        for n in walk(ast):
            if n.kind == "globalvardecl":
                globalvars.update(n.names)

    cat = collections.Counter()
    by_cat = collections.defaultdict(collections.Counter)
    assigned_inst = collections.Counter()   # user_inst, що присвоюються (без префікса або через obj.)
    read_inst = collections.Counter()
    globals_assigned, globals_read = collections.Counter(), collections.Counter()
    unknown_calls = collections.Counter()

    def classify(name, local):
        if name in local:
            return "local"
        if name in res:
            return "resource:" + res[name][0]
        if name in CONSTANTS:
            return "const"
        if name in INSTANCE_VARS:
            return "builtin_inst"
        if name in GLOBAL_VARS:
            return "builtin_global"
        if name in globalvars:
            return "globalvar"
        return "user_inst"

    for label, ast in asts:
        local = set()
        for n in walk(ast):
            if n.kind == "vardecl":
                local.update(n.names)
        assign_targets = set()
        for n in walk(ast):
            if n.kind == "assign":
                assign_targets.add(id(n.target))
                t = n.target.base if n.target.kind == "index" else n.target
                if t.kind == "var":
                    c = classify(t.name, local)
                    if c == "user_inst":
                        assigned_inst[t.name] += 1
                elif t.kind == "field":
                    if t.obj.kind == "var" and t.obj.name == "global":
                        globals_assigned[t.name] += 1
                    elif t.name not in INSTANCE_VARS:
                        assigned_inst[t.name] += 1
            elif n.kind == "call":
                if n.name not in res or res[n.name][0] != "scripts":
                    unknown_calls[n.name] += 0  # реєструємо ім'я; вбудованість перевіряється окремо
        for n in walk(ast):
            if n.kind == "var":
                c = classify(n.name, local)
                cat[c] += 1
                by_cat[c][n.name] += 1
                if c == "user_inst" and id(n) not in assign_targets:
                    read_inst[n.name] += 1
            elif n.kind == "field":
                if n.obj.kind == "var" and n.obj.name == "global":
                    globals_read[n.name] += 1
                elif n.name not in INSTANCE_VARS:
                    read_inst[n.name] += 1

    never_assigned = sorted(k for k in read_inst if k not in assigned_inst)
    globals_never_assigned = sorted(k for k in globals_read if k not in globals_assigned)
    return {
        "categories": dict(cat),
        "by_category": {k: dict(v.most_common()) for k, v in by_cat.items()},
        "user_instance_vars": sorted(set(assigned_inst) | set(read_inst)),
        "user_instance_vars_never_assigned": never_assigned,
        "globals": sorted(set(globals_assigned) | set(globals_read)),
        "globals_never_assigned": globals_never_assigned,
        "globalvar_declared": sorted(globalvars),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", "--out", default=os.path.join(ROOT, "build", "gml_symbols.json"))
    a = ap.parse_args()
    r = analyze()
    with open(a.out, "w", encoding="utf-8") as f:
        json.dump(r, f, ensure_ascii=False, indent=1)
    print("[resolve] звертань за категоріями:", dict(sorted(r["categories"].items(), key=lambda kv: -kv[1])))
    print(f"  змінних інстанса гри: {len(r['user_instance_vars'])}; глобальних (global.*): {len(r['globals'])}; "
          f"globalvar: {len(r['globalvar_declared'])}")
    print(f"  читаються, але ніде не присвоюються — інстанс ({len(r['user_instance_vars_never_assigned'])}):",
          r["user_instance_vars_never_assigned"])
    print(f"  — global ({len(r['globals_never_assigned'])}):", r["globals_never_assigned"])
    print(f"  → {a.out}")


if __name__ == "__main__":
    main()
