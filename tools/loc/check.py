#!/usr/bin/env python3
"""Чи вміщуються переклади (R8.9): python3 -I tools/loc/check.py [мова …] — рядки, ширші за своє місце на екрані

Ролі, ширини й правила переносу — ті самі, що в редакторі (roles.py; lang.c: gm_two_rows; draw.c: hm_line), шрифти — з pack_lang.
"""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from gmlc import pack_lang  # noqa: E402
from loc import extract, po, port, roles  # noqa: E402

EX = os.path.join(ROOT, "build/extracted")
LINE, LINES = 300, 3   # draw.c: hm_line


class Font:
    def __init__(self, glyphs, ja=False):
        self.g = {n + 32 if n < 95 else n: g for n, g in enumerate(glyphs)} if ja else glyphs   # у японській гліфи — за номером знака
        self.ja = ja

    def width(self, s):
        """s — bytes; позначка кнопки {X} — 16 пікселів, місце підстановки — дві цифри"""
        w = i = 0
        while i < len(s):
            c = s[i]
            if c >= 128 and self.ja:
                w += self.g[(c & 127) << 7 | s[i + 1] & 127][4]
                i += 2
                continue
            w += 2 * self.g[ord("0")][4] if 3 <= c <= 10 else 16 if c < 32 else self.g[c][4]
            i += 1
        return w


def wrap(f, s, mx):
    out = []
    for part in s.split(b"#"):
        line = b""
        for w in part.split(b" "):
            t = line + b" " + w if line else w
            if line and f.width(t) > mx:
                out.append(line)
                line = w
            else:
                line = t
        out.append(line)
    return out


def two(f, s, r):
    if not r.get("two") or b"#" in s or f.width(s) <= r.get("one", r["max"]):
        return [s]
    best, word = None, 0
    for i in range(1, len(s) - 1):
        cut = i if s[i] == 32 else i + 1 if r["two"] == 2 and s[i] == 45 else 0
        if not cut:
            continue
        a, b = s[:cut], s[i + 1:]
        w = max(f.width(a), f.width(b))
        k = 2 if w > r["max"] else int(i - word <= 2)
        if best is None or (k, w) < best[:2]:
            best = k, w, [a, b]
        word = i + 1
    return best[2] if best else [s]


def check(code):
    """[(ключ, місце, роль, що не так, текст)]"""
    kind = dict((c, k) for c, _, k in pack_lang.LANGS)[code]
    tr = pack_lang.translations(EX)[code]
    up = bytes(range(97)) + bytes(range(65, 91)) + bytes(range(123, 128)) + bytes(pack_lang.upper_table(kind))
    with open(os.path.join(EX, "fonts.json"), encoding="utf-8") as f:
        own = {m["name"]: Font(m["glyphs"]) for m in json.load(f)}
    fonts = dict(own)   # набору мови бракує шрифту — лишається шрифт гри
    fonts.update({m["name"]: Font(g, k == "ja") for _, _, m, _, g, k in pack_lang.fonts(EX) if k == kind})
    rows, pairs = extract.collect(True)
    enc = {"uk": lambda s: s.encode("cp1251"), "int": pack_lang.encode_int, "ja": lambda s: s.encode("ascii")}[kind]
    big = lambda s, en: s.translate(up) if any("A" <= c <= "Z" for c in en) and not any("a" <= c <= "z" for c in en) else s
    out = []
    for r in rows:
        roles.fix(r)
        role = roles.ROLES.get(r["role"], roles.ROLES[""])
        if r["key"] not in tr or role.get("talk") or r.get("unused"):
            continue
        if tr[r["key"]] == po.unshow(r["text"]).encode("latin-1"):   # лишилося англійським: місце — як у грі
            continue
        base = kind != "uk" and r["role"] in roles.BASE   # назви глав і масок — літерами самої гри: у них лише ASCII (lang.c: hm_base_font)
        f, s = (own if base else fonts)[role["font"]], big(tr[r["key"]], r["text"])
        if base and any(c >= 128 for c in s):
            continue   # показано буде англійською
        ls = s.split(b"#") if b"#" in s else two(f, s, role)
        lim, w = role.get("one", role["max"]) if len(ls) < 2 else role["max"], max(map(f.width, ls))
        if w > lim:
            out.append((r["key"], r["where"], r["role"], f"{w} > {lim}", s))
    f = fonts["fntScore"]
    for a, b in pairs:
        p = tr.get(port.pair_key(a, b))
        t = p.split(port.PAIR.encode()) if p else [tr.get(po.key(x), enc(x) if x.isascii() else b"") for x in (a, b)]
        t = [big(x, a) for x in t]
        if any(f.width(x) > LINE for x in t):
            ls = wrap(f, b" ".join(x for x in t if x), LINE)
            if len(ls) > LINES or max(map(f.width, ls)) > LINE:
                out.append((po.key(a), "", "репліка", f"рядків {len(ls)}", b" / ".join(t)))
    return out


def text(code, s):
    kind = dict((c, k) for c, _, k in pack_lang.LANGS)[code]
    if kind == "int":
        return "".join(chr(c) if c < 128 else pack_lang.INT_CHARS[c - 128] for c in s)
    return s.decode("cp1251") if kind == "uk" else pack_lang.ja.decode(s)


def main():
    for code in sys.argv[1:] or list(pack_lang.translations(EX)):
        bad = check(code)
        print(f"[check] {code}: не вміщується {len(bad)}")
        for k, where, role, why, s in bad:
            print(f"  {k} {role:12} {why:10} {po.show(text(code, s))}   ({where})")


if __name__ == "__main__":
    main()
