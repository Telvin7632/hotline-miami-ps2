"""Інші мови порту Updated (R8.9): рядки hotline_localization.bin (build/extracted/wad_lang.json) → ключі нашої гри (po.key).

Порт зберігає репліки рядок за рядком, як GML, тож ключ англійського рядка порту — той самий, що в гри. Тонкощі:
  * позначення кнопок (%ATTACK_CONTROL%, гліф A) → значки PlayStation, як у текстах Updated (updated_text.py);
  * числа й текст у лапках — місця підстановки («Combo x5» і «Combo x6» — один запис);
  * однаковий англійський рядок у різних розмовах буває перекладено по-різному або розбито інакше: тоді беруться пари «рядок 1 + рядок 2» (pairs);
  * чого в порту немає (карта пам'яті, 240P…) — lang/<мова>.po у git: ці тексти — наші, а не гри.
"""
import json
import os
import re
import sys
from collections import Counter

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from gmlc import updated_text  # noqa: E402
from loc import po  # noqa: E402

LANGS = ("fr", "pt", "es", "ru", "de", "pl", "ja")   # порядок порту
PAIR = "\x1f"   # між рядками репліки в ключі та перекладі пари
_ASCII = str.maketrans({"…": "...", "’": "'", "‘": "'", "“": '"', "”": '"', "„": '"', "\xa0": " ", "\u200b": ""})
# складені рядки гри, яких у порту немає одним записом: сам текст — є, решта — числа
_TAILS = (" x\x03", " \x03", ' "\x03"', " \x03s", " \x03/\x03", "\x03")
# текст порту трохи інший (виправлені помилки, інше слово) або складається з кількох рядків: ключ → шаблон, <N> — рядок порту
PARTS = {"103a1fdc": "<34>", "6a03d97e": "<338>", "32e2b487": "<482>", "89c7d609": "<1168>", "091b52bf": "<1189>",
         "7f5a85d4": "+{}<1475>", "a8ebd621": "{}/{}<1471>", "43157389": "{}/{}<1475>", "531395d4": "{} <1473>", "87e45840": "R <1481>",
         "ecea1888": "<1542> x{}", "a06be333": "<1524> x{}", "7ecd88d8": "<1510> {}%", "7558ad63": "<1511> MONO", "fc46ac68": "<1511> STEREO",
         "d8396aca": "{} <1613>"}
# у порту цих текстів іншими мовами немає взагалі: назви глав, титри (англійською)
ENGLISH = {"fbbf857b", "1c48cc04", "fc751f39"}
_DATE = re.compile(r"(\w+ \x03)(?:st|nd|rd|th)(, \x03)$")


def plain(s):
    return s.translate(_ASCII)


def clean(s):
    """переклад порту → наш: нерозривні пробіли й «…» — звичайні (у шрифтах гри їх немає), «#» — новий рядок"""
    return s.replace("\xa0", " ").replace("\u202f", " ").replace("\u200b", "").replace("…", "...").strip(" ")


def expand(s):
    try:
        return updated_text.expand_ps(s)
    except updated_text.UpdatedTextError:
        return None   # значки клавіатури або Xbox: на PS2 не вживається


def key(s):
    try:
        return po.key(plain(s))
    except UnicodeEncodeError:
        return None


def pair_key(a, b):
    return po.key(po.upper(a.strip(" ")) + PAIR + po.upper(b.strip(" ")))


_VALUE = re.compile(r'"([^"]+)"|[0-9]+')


def _values(s):
    """числа й тексти в лапках англійського рядка — у порядку місць (po.normalise)"""
    return [m[1] or m[0] for m in _VALUE.finditer(s)]


class Port:
    def __init__(self, extracted):
        with open(os.path.join(extracted, "wad_lang.json"), encoding="utf-8") as f:
            self.t = {c: {int(k): v for k, v in t.items()} for c, t in json.load(f).items()}
        self.rows = {}   # ключ англійського сегмента → [(рядок порту, номер сегмента, сегментів)]
        for i, s in self.t["en"].items():
            s = expand(s)
            if not s or not s.strip():
                continue
            segs = s.split("#")
            for j, seg in enumerate(segs):
                for v in {seg, po.normalise(seg)}:
                    k = key(v)
                    if k:
                        self.rows.setdefault(k, []).append((i, j, len(segs)))

    def segment(self, lang, at, holes):
        """переклад сегмента або None; holes — скільки місць у ключі"""
        i, j, n = at
        s = expand(clean(self.t[lang].get(i, "")))
        if s is None:
            return None
        segs = s.split("#")
        if n > 1 and len(segs) != n:
            return None
        s = segs[j].strip(" ") if n > 1 else s
        if holes:   # місце підстановки — те саме число, що в англійському рядку; порядок інший («1989年4月3日») — номер місця
            want = _values(expand(self.t["en"][i]).split("#")[j])
            order, out, at = [], "", 0
            for m in _VALUE.finditer(s):
                v = m[1] or m[0]
                k = next((k for k, w in enumerate(want) if k not in order and (w == v or w.isdigit() and v.isdigit() and int(w) == int(v))), None)
                if k is None:
                    continue
                order.append(k)
                out += s[at:m.start()] + (f'"{chr(4 + k)}"' if m[1] else chr(4 + k))
                at = m.end()
            s = out + s[at:]
            if sorted(order) != list(range(holes)):
                return None
            if order == sorted(order):
                s = re.sub("[\x04-\x0b]", po.HOLE, s)
        return s

    def one(self, lang, text):
        """переклад сегмента text (англійський, з HOLE): найчастіший серед рядків порту, перший — за рівності"""
        holes = text.count(po.HOLE)
        c = [s for s in (self.segment(lang, at, holes) for at in self.rows.get(key(text), [])) if s is not None]
        c = [s for s in c if s] or c[:1]   # порожній переклад — теж переклад: увесь текст репліки в сусідньому рядку
        if c:
            n = Counter(c)
            return max(c, key=lambda s: (n[s], -c.index(s)))
        for tail in _TAILS:   # «DOUBLE KILL x{}» = переклад «DOUBLE KILL» + « x{}»
            if text.endswith(tail) and len(text) > len(tail):
                s = self.one(lang, text[:-len(tail)])
                if s:
                    return s + tail
        m = _DATE.match(text)   # порт не має саме цього числа — береться інше того самого місяця: закінчення є лише в англійській
        for th in ("st", "nd", "rd", "th") if m else ():
            c = [s for s in (self.segment(lang, at, holes) for at in self.rows.get(key(m[1] + th + m[2]), [])) if s]
            if c:
                return Counter(c).most_common(1)[0][0]
        return None

    def parts(self, lang, k):
        return po.unshow(re.sub(r"<(\d+)>", lambda m: expand(clean(self.t[lang][int(m[1])])), PARTS[k])) if k in PARTS else None

    def pair(self, lang, a, b):
        """репліка a / b (будь-який рядок може бути порожнім): переклад двох сусідніх рядків порту або None"""
        ka, kb, c = key(a), key(b) if b.strip() else None, []
        for i, j, n in self.rows.get(ka, []):
            nxt = expand(self.t["en"].get(i + 1, "")) or ""
            if j or n > 1 or (key(nxt) != kb if kb else nxt.strip()):
                continue
            s1, s2 = (expand(clean(self.t[lang].get(x, ""))) or "" for x in (i, i + 1))
            if s1:
                c.append((s1, s2))
        if not c:
            return None
        n = Counter(c)
        return max(c, key=lambda s: (n[s], -c.index(s)))


def translate(extracted, lang, rows, pairs):
    """({ключ: переклад}, [записи без перекладу]); rows — tools/loc/extract.py: collect, pairs — [(рядок 1, рядок 2)]"""
    p = Port(extracted)
    out, miss = {}, []
    own = os.path.join(ROOT, "lang", lang + ".po")
    extra = {}
    if os.path.exists(own):
        with open(own, encoding="utf-8") as f:
            extra = {k: po.unshow(v) for k, v in po.load(f.read()).items()}
    out.update(extra)   # разом із ключами, яких у списку рядків немає («LANGUAGE EN»: підпис складає рушій)
    for r in rows:
        t = po.unshow(r["text"])
        s = extra.get(r["key"]) or p.parts(lang, r["key"])
        if s is None:
            s = p.one(lang, t)
        if s is not None:
            out[r["key"]] = s
        elif r["key"] not in ENGLISH:
            miss.append(r)
    def one(s):
        return out.get(po.key(s), out.get(po.key(po.normalise(s)), s))
    for a, b in pairs:
        s = p.pair(lang, a, b)
        if s and s != (one(a), one(b) if b.strip() else "") and po.key(a) not in extra:
            out[pair_key(a, b)] = s[0] + PAIR + s[1]
    return out, miss
