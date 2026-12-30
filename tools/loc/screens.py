#!/usr/bin/env python3
"""Написи на екранах гри всіма мовами (R8.9, D-105): чи не обрізані, чи не накладаються, чи є їхні літери у шрифті

    python3 -I tools/loc/screens.py [--langs "ru fr"] [--scenes "level mask"] [--replay запис.rec …] [--every N] [--mode 3] [--shots тека]

hm_gssim проходить сцени без растеризації й пише кожен рядок тексту з його місцем на екрані (--text-log), а тут за атласами шрифтів рахується,
де саме чорнило. Повідомляється лише про написи, які стоять на місці: поки напис в'їжджає або росте, він і мав бути за краєм.
  край    — виходить за видиму частину картинки (режим «ціле 2×»: 320×224 із 399×255), пікселів;
  поверх  — чорнило двох різних написів перетинається;
  літери  — у шрифті немає знака;
  інакше  — напис літерами самої гри (назви глав, рівнів, частин, масок, титри: мови порту лишають їх англійськими) стоїть не там або не такий,
            як у той самий кадр англійською. Законні відмінності: літера оцінки за довшим словом, «LOCKED», «pkt» замість «pts».
Для порівняння є й англійська: те, що є і в ній, — так у грі. --replay — ще й записи вводу (потрібні <запис>.start.dat*).
"""
import argparse
import collections
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from gmlc import pack_lang  # noqa: E402

EX = os.path.join(ROOT, "build/extracted")
GSSIM = os.path.join(ROOT, "build/pc/hm_gssim")
VIEW = 399, 255


def _rep(btn, first, n, step):
    return ",".join(f"{btn}@{first + k * step}-{first + k * step + 1}" for k in range(n))


OPTIONS = "DOWN@520,DOWN@540,DOWN@560,A@590,"   # головне меню: START, CONTINUE, ACHIEVEMENTS, OPTIONS, EXIT
# усе відкрито: 27 масок, 20 глав, літери, зброя; оцінки 15 (A+), рекорди — по шість цифр
SAVE = "\r\n".join(["1" * 27, "1" * 20, "1" * 16, "1" * 16, "0"] + ["15"] * 20 + ["888888"] * 20 + ["1"])
SAVES = {"next": SAVE.replace("\r\n" + "1" * 16 + "\r\n", "\r\n" + "1" * 8 + "0" * 8 + "\r\n", 1)}   # не вся зброя: рядок «скільки очок до нової»
def titles():
    """[(«… CHAPTER», назва)] — з даних гри, як їх задає вибір глави"""
    p = os.path.join(EX, "objects", "objLevelSelect.gml")
    if not os.path.exists(p):
        return []
    with open(p, encoding="utf-8") as f:
        return sorted(set(re.findall(r'global\.pretitle="([^"]*)"\s*\nglobal\.title="([^"]*)"', f.read())))


CARD = ["ours:7,free:900", "none,bad", "full:8,unread", "save:3,ours:20,1", "free:500,none,2"]
# списки бонусів — ще й такі, що дають різні «стилі гри» (objScoreDetails Create)
BONUS = [("CRACKDOWN", ["Exposure", "Execution", "Pressure Pickup", "Double Kill", "Mercy Kill", "Sharp Shooter", "Projectile Kill", "Door Slam", "Sneaky Shot", "Multi Kill", "Triple Kill",
                        "Double Exposure", "Triple Exposure", "Severe Exposure", "Double Hit", "Triple Hit", "Multi Hit", "Big Balls", "Dangerous Pickup"]),
         ("NEIGHBORS", ["Exposure"] + ["Mercy Kill"] * 3), ("FULL HOUSE", ["Exposure", "10x Combo"]), ("HOT&HEAVY", ["Exposure", "12x Combo"]), ("FUN&GAMES", ["Exposure", "7x Combo"]),
         ("RESOLUTION", ["Exposure"] * 7), ("DEADLINE", ["Exposure"] + ["Door Slam"] * 5), ("VENGEANCE", ["Exposure"] + ["Execution"] * 5)]
SCENES = {
    "menu": (900, ["--goto", "5:rmMenu", "--press", OPTIONS + _rep("DOWN", 640, 6, 30)]),
    "volume": (800, ["--goto", "5:rmMenu", "--press", OPTIONS + "DOWN@640,A@670,DOWN@720,A@750"]),
    "control": (1300, ["--goto", "400:rmControls", "--press", _rep("RIGHT", 440, 18, 45)]),
    "ach": (2300, ["--goto", "5:rmMenu", "--press", "DOWN@520,DOWN@540,A@570," + _rep("RIGHT", 700, 40, 36)]),
    "level": (2100, ["--goto", "400:rmLevelSelect", "--press", _rep("RIGHT", 440, 21, 70)]),
    "info": (2200, ["--goto", "400:rmLevelSelect", "--press", ",".join(f"A@{440 + 80 * k}-{441 + 80 * k},B@{490 + 80 * k}-{491 + 80 * k},RIGHT@{505 + 80 * k}-{506 + 80 * k}" for k in range(20))]),
    "mask": (2300, ["--goto", "400:rmTrainstationEntrance", "--press", _rep("DOWN", 560, 27, 60)]),
    "pause": (900, ["--goto", "400:rmTutorial", "--press", "START@560,DOWN@640,DOWN@700"]),
    "pause2": (900, ["--goto", "400:rmTrainstationEntrance", "--press", "A@520,START@600,DOWN@680,DOWN@740,DOWN@800"]),
    "score": (1500, ["--goto", "400:rmScore", "--gset", "myscore=99999", "--gset", "sequence=25", "--gset", "title=RESOLUTION"]),
    "next": (1500, ["--goto", "400:rmScore", "--gset", "myscore=99999", "--gset", "sequence=25", "--gset", "title=RESOLUTION"]),
    "details": (1100, ["--goto", "400:rmScoreDetails", "--gset", "sequence=25", "--gset", "myscore=999999", "--gset", "time=60000", "--gset", "title=FULL HOUSE",
                       "--gset", "bonuslist=0", "--gset", "surf1=0"]),
    **{f"bonus{_n}": (640, ["--goto", "400:rmScoreDetails", "--gset", "sequence=25", "--gset", "myscore=999999", "--gset", "time=60000", "--gset", f"title={_t}", "--gset", "bonuslist=0",
                            "--gset", "surf1=0"] + [x for b in _b for x in ("--list-add", "0:" + b)]) for _n, (_t, _b) in enumerate(BONUS)},
    "unlock": (900, ["--goto", "400:rmUnlock", "--gset", "currentmask=5"]),
    "gun": (2600, ["--goto", "400:rmWeaponUnlock", "--gset", "newguns=1"]),
    "tutor": (3000, ["--autoA", "20", "--goto", "340:rmTutorial"]),
    "band": (1500, ["--goto", "400:rmBandCredits"]),
    "bike": (2500, ["--goto", "400:rmBikeEnding"]),
    "credits": (2500, ["--goto", "400:rmCredits"]),
    "part": (900, ["--goto", "400:rmPart", "--gset", "part=1"]),
}
for _n, _k in enumerate(range(1, 13)):
    SCENES[f"hint{_k}"] = (620, ["--seed", str(_k), "--goto", "400:rmChapter", "--gset", "title=CRACKDOWN", "--gset", "pretitle=SEVENTEENTH CHAPTER", "--gset", "resetstory=0"])
    SCENES[f"mchint{_k}"] = (620, ["--seed", str(_k), "--goto", "400:rmMCChapter", "--gset", "title=FUN&GAMES", "--gset", "pretitle=SEVENTEENTH CHAPTER", "--gset", "resetstory=0"])
for _n, (_p, _t) in enumerate(titles()):   # картка кожного рівня; у глав Байкера й у лікарні — свої об'єкти
    for _r, _room in (("", "rmChapter"), ("mc", "rmMCChapter"), ("hosp", "rmHospitalTitle")):
        if not _r or _t in ("SAFEHOUSE", "FUN&GAMES", "PRANKCALL", "RESOLUTION") and _r == "mc" or _t == "TRAUMA" and _r == "hosp":
            SCENES[f"{_r}title{_n}"] = (640, ["--goto", "400:" + _room, "--gset", "title=" + _t, "--gset", "pretitle=" + _p, "--gset", "resetstory=0"])
for _n, _c in enumerate(CARD):
    SCENES[f"card{_n}"] = (1000, ["--goto", "5:rmMenu", "--card", _c, "--press", "A@420," + OPTIONS + "DOWN@640,DOWN@660,DOWN@680,A@700,A@760,DOWN@800,A@840"])
for _k in range(1, 8):
    SCENES[f"cardfail{_k}"] = (700, ["--goto", "5:rmMenu", "--card", "ours:7,free:900", "--card-fail", f"420-690:{_k}:0"])


class Fonts:
    """чорнило гліфів: (шрифт, код) → (x0, y0, x1, y1, крок, зсув)"""

    def __init__(self, code):
        from PIL import Image
        self.kind = dict((c, k) for c, _, k in pack_lang.LANGS).get(code, "")
        self.f = {}
        with open(os.path.join(EX, "fonts.json"), encoding="utf-8") as f:
            for m in json.load(f):
                self.f[m["index"]] = [m["name"], os.path.join(EX, "fonts", m["name"] + ".png"), m["glyphs"], 0]
        for _, new, m, atlas, glyphs, kind in pack_lang.fonts(EX):
            if kind == self.kind:
                self.f[new] = [m["name"] + "/" + kind, atlas, glyphs, kind == "ja"]
        self.open, self.ink = Image.open, {}

    def name(self, font):
        return self.f[font][0]

    def glyph(self, font, c):
        k = font, c
        if k not in self.ink:
            f = self.f[font]
            if isinstance(f[1], str):
                f[1] = self.open(f[1]).convert("L")
            if c < 32:
                self.ink[k] = 0, 0, 16, 16, 16, 0   # значок кнопки
            else:
                n = (c - 32 if c < 127 else c - 256) if f[3] else c
                g = f[2][n] if 0 <= n < len(f[2]) else [0] * 6
                b = f[1].crop((g[0], g[1], g[0] + g[2], g[1] + g[3])).getbbox() if g[2] and g[3] else None
                self.ink[k] = (*(b or (0, 0, 0, 0)), g[4], g[5])
        return self.ink[k]

    def text(self, cs):
        out = ""
        for c in cs:
            if c < 32:
                out += "{%d}" % c
            elif c < 127:
                out += chr(c)
            elif self.kind == "int":
                out += pack_lang.INT_CHARS[c - 128] if c > 127 else "?"
            elif self.kind == "ja":
                out += pack_lang.ja.chars[c - 256] if c >= 256 else "?"
            else:
                out += bytes([c]).decode("cp1251", "replace")
        return out


def read(path, fonts, first, own=None):
    """{кадр: [(текст, шрифт, [x0, y0, x1, y1])]}, видима частина, {(текст, шрифт): знаків немає}; own — сюди написи шрифтами самої гри"""
    frames, crop, lost = collections.defaultdict(list), (0, 0, *VIEW), {}
    with open(path) as f:
        for line in f:
            w = line.split()
            if int(w[1]) < first:
                continue
            fr, font, miss, left, top = int(w[1]), int(w[3]), int(w[4]), int(w[5]), int(w[6])
            m = [int(v) for v in w[7].split(",")]
            crop = m[0], m[1], VIEW[0] - m[2], VIEW[1] - m[3]
            a = [float(v) for v in w[8:14]]
            cs = [int(v) for v in w[14:]]
            x, box = left, None
            for c in cs:
                g = fonts.glyph(font, c)
                if g[2] > g[0]:
                    b = x + g[5] + g[0], top + g[1], x + g[5] + g[2], top + g[3]
                    box = b if not box else (min(box[0], b[0]), min(box[1], b[1]), max(box[2], b[2]), max(box[3], b[3]))
                elif c > 32:
                    miss += 1
                x += g[4]
            t = fonts.text(cs).strip()
            if own is not None and "/" not in fonts.name(font) and t:
                own[fr][font, t, round(a[2] + left * a[0]), round(a[5] + top * a[4]), round(a[0], 2), round(a[4], 2)] += 1
            if miss:
                lost[t, font] = miss
            if not box:
                continue
            p = [(a[0] * px + a[1] * py + a[2], a[3] * px + a[4] * py + a[5]) for px in (box[0], box[2]) for py in (box[1], box[3])]
            b = [min(q[0] for q in p), min(q[1] for q in p), max(q[0] for q in p), max(q[1] for q in p)]
            for o in frames[fr]:   # обведення й шари — один напис
                if o[0] == t and o[1] == font and abs(o[2][0] + o[2][2] - b[0] - b[2]) < 24 and abs(o[2][1] + o[2][3] - b[1] - b[3]) < 48:
                    o[2][:] = min(o[2][0], b[0]), min(o[2][1], b[1]), max(o[2][2], b[2]), max(o[2][3], b[3])
                    break
            else:
                frames[fr].append((t, font, b))
    return frames, crop, lost


def differ(own, english, fonts):
    """[(«інакше», кадрів, 0, шрифт і текст)] — написи шрифтами гри, яких у тому ж кадрі англійською немає"""
    n, what = collections.Counter(), collections.defaultdict(list)
    for fr, c in own.items():
        left = c - english.get(fr, collections.Counter())
        # округлення: сусідній піксель — той самий
        left = [k for k in left if not any((k[0], k[1], k[2] + x, k[3] + y, *k[4:]) in english.get(fr, ()) for x in (-1, 0, 1) for y in (-1, 0, 1))]
        for f in {k[0] for k in left}:
            n[f] += 1
            t = [k[1] for k in left if k[0] == f]
            if len(t) > len(what[f]):
                what[f] = t
    return [("інакше", k, 0, f"{fonts.name(f)}: {' '.join(dict.fromkeys(what[f]))[:60]}") for f, k in n.items()]


def analyse(path, fonts, first=0, own=None, edge=1.0, still=3.0, least=8):
    """[(що, скільки кадрів, найбільше, текст)] для написів, що стоять на місці"""
    frames, crop, lost = read(path, fonts, first, own)
    out = [("літери", n, 0, f"{fonts.name(f)}: {t}") for (t, f), n in lost.items()]
    clip, over, seen, prev = {}, {}, collections.Counter(), []
    for fr in sorted(frames):
        rest = [i for i in frames[fr] if any(i[0] == p[0] and i[1] == p[1] and max(abs(u - v) for u, v in zip(i[2], p[2])) <= still for p in prev)]
        prev = frames[fr]
        for t, f, b in rest:
            if b[2] < crop[0] or b[0] > crop[2] or b[3] < crop[1] or b[1] > crop[3]:
                continue   # зовсім за краєм — чекає свого часу
            seen[t, f] += 1
            d = max(crop[0] - b[0], b[2] - crop[2], crop[1] - b[1], b[3] - crop[3])
            if d > edge:
                n, w, _ = clip.get((t, f), (0, 0, 0))
                clip[t, f] = n + 1, max(w, d), fr
        big = [i for i in rest if len(i[0]) > 1]
        for k, p in enumerate(big):
            for q in big[:k]:
                w, h = min(p[2][2], q[2][2]) - max(p[2][0], q[2][0]), min(p[2][3], q[2][3]) - max(p[2][1], q[2][1])
                if p[0] != q[0] and min(w, h) > edge:
                    key = tuple(sorted((p[0], q[0])))
                    n, m, _ = over.get(key, (0, 0, 0))
                    over[key] = n + 1, max(m, min(w, h)), fr
    out += [("край", n, round(d), f"{fonts.name(f)}: {t}  (кадр {fr})") for (t, f), (n, d, fr) in clip.items() if n >= least and n * 5 >= seen[t, f]]
    out += [("поверх", n, round(d), f"{a}  ×  {b}  (кадр {fr})") for (a, b), (n, d, fr) in over.items() if n >= least]
    return out, sum(seen.values()), len(seen)


def run(code, scene, a, shots=None):
    d = tempfile.mkdtemp(prefix="hm_scr_")
    try:
        n = [c for c, *_ in pack_lang.LANGS].index(code)
        args = [GSSIM]
        if scene in SCENES:
            frames, extra = SCENES[scene]
            first = 401 if any(x.startswith("400:") for x in extra) else 0   # до того — меню, воно має свою сцену
            with open(os.path.join(d, "s.dat"), "w", newline="") as f:
                f.write(SAVES.get(scene, SAVE))
            with open(os.path.join(d, "s.dat.ach"), "w", newline="") as f:   # усі досягнення вже є: їхні плашки не лягають на сцену
                f.write("1" * 35 + "\r\n39\r\n45\r\n495\r\n1774\r\n7")
            if "--seed" not in extra:
                args += ["--seed", "5"]
        else:   # запис вводу: мова в рядку U, у початковому файлі гучності її прибрано — інакше гра повернула б ту, з якою грали
            frames, extra = 10 ** 7, ["--replay", os.path.join(d, "r.rec")]
            with open(scene, encoding="utf-8") as f, open(os.path.join(d, "r.rec"), "w", encoding="utf-8") as g:
                g.writelines(f"U {n}\n" if x.startswith("U ") else x for x in f)
                f.seek(0)
                for x in f:
                    if x[:2] in ("P ", "E "):
                        last = int(x.split()[1])
            frames, first = last + 60, 0
            for x in ("", ".ach"):
                if os.path.exists(scene[:-4] + ".start.dat" + x):
                    shutil.copy(scene[:-4] + ".start.dat" + x, os.path.join(d, "s.dat" + x))
        log = os.path.join(d, "text.log")
        with open(os.path.join(d, "s.dat.vol"), "w", newline="") as f:
            f.write(f"30.000\r\n100.00\r\n0\r\n0\r\n{n}")
        args += [str(frames), "--quiet", "--layout", "ps", "--mode", str(a.mode), "--lang", code, "--save", os.path.join(d, "s.dat"), "--text-log", f"{log}:{a.every}"] + extra
        args += ["--no-raster"]
        r = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, timeout=1800, errors="replace")
        if r.returncode:
            return [("ЗБІЙ", r.returncode, 0, r.stdout[-300:] + r.stderr[-300:])], 0, 0
        own = collections.defaultdict(collections.Counter) if scene in SCENES else None
        res = analyse(log, FONTS[code], first, own, least=max(2, 8 // a.every))
        if own is not None:
            if code == "en":
                ENGLISH[scene, a.mode, a.every] = own
            elif FONTS[code].kind != "uk" and (scene, a.mode, a.every) in ENGLISH:
                res[0].extend(differ(own, ENGLISH[scene, a.mode, a.every], FONTS[code]))
        return res
    finally:
        shutil.rmtree(d, ignore_errors=True)


FONTS = {}
ENGLISH = {}   # написи шрифтами гри англійською — з ними порівнюються решта мов, тож англійська йде першою


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--langs", default=" ".join(c for c, *_ in pack_lang.LANGS))
    ap.add_argument("--scenes", default=" ".join(SCENES))
    ap.add_argument("--replay", nargs="*", default=[])
    ap.add_argument("--every", type=int, default=2)
    ap.add_argument("--mode", type=int, default=3)
    ap.add_argument("-j", type=int, default=6)
    ap.add_argument("-v", action="store_true", help="скільки написів побачено в кожній сцені")
    a = ap.parse_args()
    langs, scenes = a.langs.split(), a.scenes.split() + a.replay
    for c in langs:
        FONTS[c] = Fonts(c)
    with ThreadPoolExecutor(a.j) as ex:
        FONTS.setdefault("en", Fonts("en"))
        list(ex.map(lambda s: run("en", s, a), [s for s in scenes if s in SCENES]))
        jobs = {(c, s): ex.submit(run, c, s, a) for c in langs for s in scenes}
        total = 0
        for c in langs:
            print(f"== {c}")
            for s in scenes:
                bad, n, k = jobs[c, s].result()
                name = os.path.basename(s)
                if a.v:
                    print(f"  {name}: різних написів {k}, показів {n}")
                for what, cnt, d, t in sorted(set(bad)):
                    total += 1
                    print(f"  {name:9} {what:7} {d:4} px, кадрів {cnt:4}: {t}")
    print(f"усього: {total}")


if __name__ == "__main__":
    main()
