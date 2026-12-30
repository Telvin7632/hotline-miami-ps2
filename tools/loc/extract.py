#!/usr/bin/env python3
"""Рядки гри для перекладу (R8.1): python3 -I tools/loc/extract.py [-o build/loc/strings.json] [--list]

Джерело — той самий код, що й у збірці, з накладками (codegen_c.load_sources). Одиниця перекладу — сегмент між «#» (новий рядок): гра шукає
переклад за сегментами, коли малює (src/gm/lang.c). Береться те, що справді показують: присвоєння й виклики з таблиць нижче; решта літералів —
файли, ключі, порівняння. Складені рядки ("YOU GOT "+string(n)+"pts") — з «{}» на місці чисел. Тексти рушія — з src/gm/card.c, achieve.c і
назв досягнень.
"""
import argparse
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from gmlc.codegen_c import load_sources  # noqa: E402
from gmlc.parser import Node, parse  # noqa: E402
from loc import po  # noqa: E402

# змінні, які малюються; решта (song, file, dll, grade, credit, band — імена людей і гуртів) — ні
SHOWN = set("""line1 line2 question1 question2 alt hint name description title pretitle text gun chapter leveltitle move type condition ammostring parttitle
finishstring topic scorestring choice month bonuses credits creditlist disclaimer mystring str parscore restarttext""".split())
CALLS = {"draw_text": 2, "draw_text_transformed": 2, "draw_text_color": 2, "ds_list_add": 1, "string_width": 0, "hm_text_grow": 2}
DIALOGUE = ("line1", "line2", "question1", "question2")
SKIP_SCRIPTS = {"scrGetMessageFrench",   # маска, що перемикає репліки на французьку, — жарт самої гри
                "scrCountSpritesSize", "scrExportSprites"}   # інструменти розробників гри
# чого на PS2 не видно: клавіатура й миша, Steam, попередження про драйвери й відеопам'ять ПК, пункти меню exe
PC_ONLY = re.compile(r"360 (GAME)?PAD|SURFACES|ADVANCED|clear blood|AlienWare|SOUND( on| off|)$|\[(SHIFT|SPACE|RIGHT MOUSE|LEFT|enter)|PLEASE UPDATE YOUR GAMEPAD|BEFORE ENABLING"
                     r"|WANT TO PROCEED|LATEST GAMEPAD|DOWNLOADED FREE|YOUR SYSTEM IS|OUT OF VIDEO|PLEASE RESTART THE|IF YOU ARE GETTING|BETWEEN FLOORS|RESOLUTION$|LANGUAGE$|YES/$|ENTER TO PROCEED"
                     r"|{}-keys")
# імена в титрах не перекладаються: із цих списків — лише заголовки
CREDIT_HEADS = re.compile(r"(?i)published by|thanks to|friends and|testers|the end|a game by|design by|artist|thank you")
VAR = "\x04"   # невідоме значення: у лапках стане HOLE, інакше сегмент не береться


def var_name(n):
    if n.kind == "var":
        return n.name
    if n.kind == "field":
        return n.name
    if n.kind == "index":
        return var_name(n.base)
    return "?"


def text_of(n):
    """вираз → можливий текст: літерал, число → HOLE, інше → VAR"""
    if n.kind == "str":
        return n.value
    if n.kind == "binary" and n.op == "+":
        return text_of(n.left) + text_of(n.right)
    if n.kind == "num" or n.kind == "call" and n.name in ("string", "round", "floor"):
        return po.HOLE
    if n.kind == "call" and n.name in ("string_upper", "hm_pick"):   # hm_pick(s, t, …): t — те саме без «LEVEL: »
        return text_of(n.args[0])
    return VAR


def cond_text(n):
    if n.kind == "binary" and n.op in ("==", "&&", "||", "!="):
        return f"{cond_text(n.left)}{ {'==': '=', '&&': ' і ', '||': ' або ', '!=': '≠'}[n.op]}{cond_text(n.right)}"
    if n.kind in ("var", "field"):
        return n.name
    if n.kind == "num":
        return f"{n.value:g}" if isinstance(n.value, float) else str(n.value)
    if n.kind == "str":
        return repr(n.value)
    return "…"


class Collector:
    def __init__(self, ps_text):
        self.ps, self.rows = ps_text, []   # (текст, місце, роль, блок)

    def add(self, s, where, role, block):
        s = self.ps.get(s, s)   # розкладка PS: текст зі значками кнопок
        self.rows.append((s, where, role, block))

    def run(self, code, where):
        self.where, self.conds, self.speaker, self.alts = where, [], "", {}
        self.stmt(parse(code))

    def block(self):
        return " · ".join(c for c in self.conds if c != "…") + (f" [{self.speaker}]" if self.speaker else "")

    def stmt(self, n):
        if isinstance(n, list):
            for x in n:
                self.stmt(x)
            return
        if not isinstance(n, Node):
            return
        if n.kind == "if":
            c = cond_text(n.cond)
            keep = self.speaker
            self.conds.append(c)
            self.stmt(n.then)
            self.conds.pop()
            self.speaker = keep
            if n.els is not None:
                self.conds.append(f"не ({c})")
                self.stmt(n.els)
                self.conds.pop()
            return
        if n.kind == "assign":
            v = var_name(n.target)
            if v == "sprite" and n.value.kind == "var":
                self.speaker = n.value.name
            if v in SHOWN:
                self.shown(n.value, v, n)
            self.expr(n.value)
            return
        for x in n.a.values():
            if isinstance(x, Node) and x.kind in ("binary", "call", "unary", "index"):
                self.expr(x)
            else:
                self.stmt(x)

    def shown(self, value, role, node=None):
        s = text_of(value)
        if role == "parscore":   # малюється лише як string(очки)+parscore (objScoreStats)
            s = po.HOLE + s
        slot = f"{role}[{cond_text(node.target.idx[0]) if node is not None and node.target.kind == 'index' and node.target.idx else ''}]"
        if node is not None and node.op == "+=":   # alt[3]="RESOLUTION " … alt[3]+="480I"
            if value.kind == "str":
                for base in self.alts.get(slot, []):
                    self.add(base + s, f"{self.where}:{value.line}", role, self.block())
            return
        if node is not None and value.kind == "str" and s.endswith(" "):
            self.alts.setdefault(slot, []).append(s)
        self.add(s, f"{self.where}:{value.line}", role, self.block())

    def expr(self, n):
        if isinstance(n, list):
            for x in n:
                self.expr(x)
        elif isinstance(n, Node):
            if n.kind == "call" and n.name in CALLS and len(n.args) > CALLS[n.name]:
                self.shown(n.args[CALLS[n.name]], n.name)
            for x in n.a.values():
                self.expr(x)


def engine_texts():
    """тексти рушія: рядки з великими літерами в card.c і назви та описи досягнень"""
    yield "LANGUAGE EN", "lang.c", "alt", ""   # підпис мови дописує hm_lang_name; слово — однакове для всіх
    for f in ("card.c", "achieve.c"):
        with open(os.path.join(ROOT, "src/gm", f), encoding="utf-8") as h:
            for ln, line in enumerate(h, 1):
                if "printf" in line and "snprintf" not in line or line.lstrip().startswith(("#", "/*", "*")):
                    continue
                for s in re.findall(r'"((?:[^"\\]|\\.)*)"', line.split("/*")[0]):
                    if re.search(r"[A-Z]{2}", s) and " " in s and s != ", IN USE":
                        for tail in ("", ", IN USE") if "%s" in s else ("",):   # card.c: зайнята карта
                            yield s.replace("%s", tail).replace("%d", po.HOLE), f"{f}:{ln}", "рушій", ""
    p = os.path.join(ROOT, "build/game/gm_achieve.inc")
    if os.path.exists(p):
        with open(p, encoding="utf-8") as h:
            for ln, line in enumerate(h, 1):
                for s in re.findall(r'"((?:[^"\\]|\\.)*)"', line):
                    if re.search(r"[A-Z]{2}", s) and not s.startswith("ACH_"):   # назва, умова
                        yield s, f"досягнення:{ln}", "досягнення", ""


def pairs(rows):
    """репліки: [(рядок 1, рядок 2)] — сусідні line1 і line2 (question1 і question2) з одного місця"""
    out = []
    for (a, wa, ra, _), (b, wb, rb, _) in zip(rows, rows[1:]):
        if ra in ("line1", "question1") and rb == ra[:-1] + "2" and wa.split(":")[0] == wb.split(":")[0] and VAR not in a + b and "#" not in a + b:
            if (a, b) not in out:
                out.append((a, b))
    return out


def collect(with_pairs=False):
    sym, scripts, objects, rooms, ps_text, _ = load_sources()
    c = Collector(ps_text)
    for name, code in scripts.items():
        if name not in SKIP_SCRIPTS:
            c.run(code, name)
    for o in objects:
        for e in o["events"]:
            for a in e["actions"]:
                if a["kind"] == 7 and a["args"]:
                    c.run(a["args"][0], f"{o['name']} {e['name']}")
    for r in rooms:
        for code in [r["creation_code"]] + [i["creation_code"] for i in r["instances"]]:
            if code.strip():
                c.run(code, r["name"])
    months = sorted({s for s, _, role, _ in c.rows if role == "month"})   # objDateRewind складає дату сам: місяць, число, закінчення
    c.rows = [r for r in c.rows if r[2] != "month"]
    for m in months:
        for nth in ("st", "nd", "rd", "th"):
            c.add(f"{m} {po.HOLE}{nth}, {po.HOLE}", "objDateRewind Create", "text", "")
    for row in engine_texts():
        c.add(*row)

    segs = []   # (сегмент, місце, роль, блок)
    for s, where, role, block in c.rows:
        for seg in s.split("#"):
            if role in ("creditlist", "credits") and not CREDIT_HEADS.search(seg):
                continue
            if role != "title" and PC_ONLY.search(po.show(seg).strip()) or re.search(r"xbox=0|не \([^)]*xbox=1", block):
                continue
            seg = re.sub(r'"%s"' % VAR, '"%s"' % po.HOLE, seg).strip(" ")
            if VAR in seg:   # невідома частина: переклад шукатиметься за самим її значенням
                continue
            if len(re.sub(r"[^A-Za-z]", "", seg)) >= 2:
                segs.append((seg, where, role, block))
    # однакові тексти з різними числами — один запис
    groups = {}
    for seg, *_ in segs:
        groups.setdefault(po.upper(po.normalise(seg)), set()).add(po.upper(seg))
    out, index = [], {}
    for seg, where, role, block in segs:
        norm = po.normalise(seg)
        g = groups[po.upper(norm)]
        if po.HOLE in seg or norm != seg and (len(g) >= 3 or po.upper(norm) in g):
            seg = norm
        k = po.key(seg)
        if k in index:
            e = out[index[k]]
            if po.upper(e["text"]) != po.upper(po.show(seg)):
                raise SystemExit(f"однаковий ключ {k}: {e['text']!r} і {seg!r}")
            e["uses"] += 1
            e["at"].append((where, role))
            continue
        index[k] = len(out)
        out.append({"key": k, "text": po.show(seg), "where": where, "role": role, "block": block, "uses": 1, "at": [(where, role)]})
    return (out, pairs(c.rows)) if with_pairs else out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", "--out", default=os.path.join(ROOT, "build/loc/strings.json"))
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    rows = collect()
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, "w", encoding="utf-8") as f:
        json.dump(rows, f, ensure_ascii=False, indent=1)
    if a.list:
        for r in rows:
            print(r["key"], r["role"], "|", r["where"], "|", r["block"], "|", r["text"])
    n = sum(len(r["text"]) for r in rows)
    print(f"[loc] → {a.out}: рядків {len(rows)}, з них репліки {sum(r['role'] in DIALOGUE for r in rows)}, літер {n}")


if __name__ == "__main__":
    main()
