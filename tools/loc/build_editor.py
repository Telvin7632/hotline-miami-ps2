#!/usr/bin/env python3
"""Офлайн-редактор перекладу (R8.3): python3 -I tools/loc/build_editor.py → build/loc/editor.html

Одна сторінка без сервера й мережі: тексти гри, шрифти з кирилицею й наявний lang/uk.po — всередині, тож файл — похідне від гри й лишається в
build/. Відкрити у Chrome або Edge: вони пишуть uk.po прямо на місце, інші браузери — у «Завантаження». Чернетка зберігається сама (localStorage).
"""
import base64
import io
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from loc import cyrillic, extract, po  # noqa: E402
from loc.roles import ROLES, fix  # noqa: E402

# сцени з діалогами, що не в scrGetMessage
SCENES = {"scrDialogueGetAnswers": "Фінал: прибиральники, відповіді", "objFinalDialogue Create": "Фінал: прибиральники, запитання", "objFinalDialogue2 Create": "Фінал: прибиральники, розв'язка"}


def group(r):
    """розділ у списку: діалоги — за кімнатою (умова room=… у коді), решта — за роллю"""
    if r["role"] in ("line1", "line2", "question1", "question2"):
        m = re.search(r"room=(\w+)", r["block"])
        at = r["where"].split(":")[0]
        return SCENES.get(at) or ("Діалоги · " + m[1] if m else "Діалоги · інше")
    return ROLES.get(r["role"], {}).get("group") or "Інше"


def header(r):
    b = " · ".join(p for p in r["block"].split(" · ") if "maskindex" not in p and not p.startswith(("room=", "xbox=")))
    b = re.sub(r"argument0=(\d+)", r"варіант \1", b).replace("argument0=", "")
    return re.sub(r"\[spr(\w+)\]", r"— говорить \1", b).strip(" ·")


def main():
    from PIL import Image
    rows = extract.collect()
    for r in rows:
        fix(r)
        r.pop("at")
        r["group"], r["block"] = group(r), header(r)
    ex = os.path.join(ROOT, "build/extracted")
    with open(os.path.join(ex, "fonts.json"), encoding="utf-8") as f:
        metas = {m["name"]: m for m in json.load(f)}
    fonts = {}
    for n in {r["font"] for r in ROLES.values()}:
        m = metas[n]
        atlas, glyphs = cyrillic.extend(cyrillic.Font(m, Image.open(os.path.join(ex, "fonts", re.sub(r"[^A-Za-z0-9_.-]", "_", n) + ".png")).convert("L")))
        white = Image.new("LA", atlas.size, (255, 0))
        white.putalpha(atlas)
        b = io.BytesIO()
        white.save(b, "PNG", optimize=True)
        fonts[n] = {"g": glyphs, "h": max(g[3] for g in glyphs[32:]), "png": "data:image/png;base64," + base64.b64encode(b.getvalue()).decode()}
    p = os.path.join(ROOT, "lang", "uk.po")
    tr = {}
    if os.path.exists(p):
        with open(p, encoding="utf-8") as f:
            tr = po.load(f.read())
    data = json.dumps({"rows": rows, "fonts": fonts, "roles": ROLES, "tr": tr, "head": po.HEAD}, ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")
    with open(os.path.join(ROOT, "tools/loc/editor_template.html"), encoding="utf-8") as f:
        page = f.read()
    assert page.count("/*DATA*/null") == 1
    out = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(ROOT, "build/loc/editor.html")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        f.write(page.replace("/*DATA*/null", data))
    print(f"[loc] → {out}: рядків {len(rows)}, перекладено {sum(r['key'] in tr for r in rows)}, {os.path.getsize(out) // 1024} КБ")


if __name__ == "__main__":
    main()
