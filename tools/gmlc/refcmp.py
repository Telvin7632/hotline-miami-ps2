#!/usr/bin/env python3
"""Звірка рушія з еталоном refgm.py (R3, R5): той самий ввід, покадрове порівняння всього стану.

    python3 -I tools/gmlc/refcmp.py [КІМНАТА | ІНДЕКС …] [--frames 4000] [--bots 1,2] [--save saves.dat] [--rewind 200] [-j 14] [--cover [ШАБЛОН]]

Без кімнат — усі 152. Кожен прогін: бот (refbot.py) грає в еталоні й записує ввід, цей самий ввід програє рушій зі справжнього
src/gm і транспільованої гри, зібраний із дійсними double (tests/refgm_dump.c), і на кожному кадрі порівнюються: кімната, зерно
генератора, порядок головного списку, у кожного інстанса 32 вбудовані поля (маска, bbox, рух, будильники, шлях) і всі його
змінні. Розкладка — exe, тобто оригінальна гра без накладок Updated.

Потрібні build/extracted і build/game (make -f Makefile.pc gen). Код виходу 1 — є розбіжність; ввід такого прогону лишається в
build/refcmp/ і відтворюється: tests/refgm_dump.c, рядок «запуск».
"""

import argparse
import collections
import glob
import json
import os
import re
import subprocess
import sys
import traceback
from concurrent.futures import ProcessPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.dirname(HERE))

from gmlc.gm7_builtins import INSTANCE_VARS  # noqa: E402
from gmlc.refbot import Bot  # noqa: E402
from gmlc.refgm import EXT, Engine, Vars  # noqa: E402

OUT = os.path.join(ROOT, "build", "refcmp")
PAD = ("buttons", "lx", "ly", "rx", "ry", "lt", "rt")
# Стан, який гра задає по дорозі в кімнату, а перехід --goto пропускає (назва рівня для титулів та ін.)
GLOBALS = {"title": "THE METRO", "factor": 1.0, "ending": 0.0, "drawscore": 0.0, "combo": 0.0}
# (об'єкт, змінна): відомі відмінності збірки від exe, які на гру не впливають
KNOWN = {
    ("objMaskMenu", "image_index"),   # 27-й кадр sprMasksBig — Рассел (D-99); код меню свого image_index не читає
    ("objShowControls", "i"),         # лічильник циклу малювання: накладка меню (D-89) додає рядки
    ("objEffector", "nothing"),       # заглушка «nothing=1»: накладка scrXboxEffectorStart (updated_rest.py) пише в неї 0
}
MENU = ("rmTutorial", "rmMenu", "rmSequence1")   # сюди веде смерть чи рестарт після штучного переходу


LOST = ("objPlayerDead", "objPlayerBombDead", "objPantherBite")   # гравець загинув


def build():
    """→ шлях до refgm_dump (рушій зі збірки DOUBLE=1)"""
    r = subprocess.run(["make", "-f", "Makefile.pc", "DOUBLE=1", f"-j{os.cpu_count() or 4}", "build/pc_double/hm_headless"], cwd=ROOT,
                       capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(r.stderr[-3000:])
    src = [os.path.relpath(c, ROOT)[:-2] for d in ("build/game", "src/gm") for c in glob.glob(os.path.join(ROOT, d, "*.c"))]
    src += ["src/platform/pc/" + n for n in ("plat_null", "script_input", "input_record", "debug_carry", "debug_objlog")]
    os.makedirs(OUT, exist_ok=True)
    exe = os.path.join(OUT, "refgm_dump")
    tmp = f"{exe}.{os.getpid()}"   # перейменування: інший прогін, що саме йде, далі працює зі своїм файлом
    r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-Werror", "-DGM_INST_INLINE", "-DGM_REAL_DOUBLE", "-Isrc/gm", "-Ibuild/game",
                        "-Isrc/platform/pc", "-o", tmp, "tools/gmlc/tests/refgm_dump.c"]
                       + [f"build/pc_double/{s}.o" for s in src] + ["-lz", "-lm"], cwd=ROOT, capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(r.stderr[-3000:])
    os.replace(tmp, exe)
    return exe


def engine(save=None):
    e = Engine(lenient=True)
    e.files.update({"steamoff": "", "xbox": "", "exposed.lvl": ""})   # маркери платформи (D-46, D-95)
    if save:
        with open(save, encoding="latin1", newline="") as f:
            e.files["saves.dat"] = f.read()
    e.boot()
    return e


def apply(e, k, row, gset):
    """рядок вводу кадру k: кнопки lx ly rx ry lt rt [кімната [об'єкт x y]…]"""
    if k == 1:
        e.G.update(gset)
    new = [row[q:q + 3] for q in range(8, len(row) - 2, 3)]
    for ob, x, y in new:   # об'єкт + 10000 — persistent, до зміни кімнати (гравець переходить у ній, як у грі)
        if ob >= 10000:
            e.create(ob - 10000, float(x), float(y)).persistent = 1.0
    if len(row) > 7 and row[7] >= 0:
        e.pending = ("room", row[7])
    for ob, x, y in new:
        if ob < 10000:
            e.create(ob, float(x), float(y))
    e.pad = dict(zip(PAD, row))
    e.step()


BTN = {"A": 0x1000, "B": 0x2000, "X": 0x4000, "Y": 0x8000, "START": 0x10, "BACK": 0x20, "UP": 1, "DOWN": 2, "LEFT": 4, "RIGHT": 8,
       "LB": 0x100, "RB": 0x200, "LSTICK": 0x40, "RSTICK": 0x80}


def scenario(frames, spec, every=0, goto=None):
    """рядок --press (script_input.h), --autoA і --goto (кадр, номер кімнати) → рядки вводу"""
    rows = [[0] * 7 + [-1] for _ in range(frames)]
    for k in range(1, frames if every else 0):
        rows[k][0] |= BTN["A"] if k % every < 2 else 0
    for t in filter(None, spec.strip().split(",")):
        key, at = t.split("@")
        a, _, b = at.partition("-")
        for k in range(int(a), min(int(b) if b else int(a) + 1, frames)):
            if "=" in key:
                axis, v = key.split("=")
                rows[k][("", "LX", "LY", "RX", "RY", "LT", "RT").index(axis)] = int(v)
            else:
                rows[k][0] |= BTN[key]
    if goto:
        rows[goto[0]][7] = goto[1]
    return rows


def play(frames, seed, room, gset, save=None, rewind=0):
    """бот грає в еталоні → рядки вводу. rewind — скільки разів після смерті відмотати стан на кілька секунд назад і спробувати
    інакше: у рядки йде лише остання спроба, тож рушій програє її від початку, як звичайний запис"""
    e = engine(save)
    b = Bot(e, seed, hunt=rewind > 0)
    rows, here, last, back, far, fails, jump, used, hunt = [], 0, None, [], 0, 0, 0, 0, rewind > 0
    while len(rows) < frames and not e.ended:
        k = len(rows)
        if hunt and k > 360 and e.pending is None:
            alive = any(not i.dead for i in e.fam.get(b.n["objPlayer"], ()))
            if alive and (k % 45 == 0 or not back or back[-1][4] != e.room):
                back = back[-60:] + [(k, e.freeze(), here, last, e.room)]
            elif not alive and back and rewind and any(not i.dead for n in LOST for i in e.fam.get(b.n[n], ())):
                fails = 1 if k > far + 90 else fails + 1   # далі, ніж раніше, — знову з найближчої точки
                far, rewind, used = max(far, k), rewind - 1, used + 1
                del back[max(1, len(back) - fails // 4):]
                k, blob, here, last, _ = back[-1]
                e.thaw(blob)
                b.forget(f"{seed}/{used}")
                del rows[k:]
        pad = {**dict.fromkeys(PAD, 0), "buttons": 0x1000 if k and k % 20 < 2 else 0} if k < 340 else b.step()   # заставки й меню
        go, new = -1, []
        if k == 340:
            go, here = room, k
        elif k > 400:
            if e.room != last:
                here = k
            if e.room != room and k - here > (60 if e.room_names[e.room] in MENU else 900 if not hunt else 1e9):
                go, here = room, k
        last = e.room
        if go >= 0:
            jump = k
        door = b.entry(go) if go >= 0 and hunt else None
        if door:
            new = [(door[0] + 10000, *door[1:])]
        if k > 340 and k == here + 6 and e.pending is None and (not hunt or k < jump + 9):
            new = b.arrive()
        rows.append([pad[x] for x in PAD] + [go] + [v for t in new for v in t])
        apply(e, k, rows[-1], gset)
    return rows


class Diff:
    """стан рушія, відновлений із виводу refgm_dump, і порівняння з еталоном"""

    def __init__(self, e, known=KNOWN, eps=1e-6):
        self.e, self.known, self.eps = e, known, eps
        self.state, self.order, self.head = {}, [], None
        self.values = 0
        self.extra = set()
        if not hasattr(Diff, "words"):   # імена, які є в оригінальному GML; решта — накладки
            Diff.words = set()
            for f in glob.glob(os.path.join(EXT, "*", "*.gml")) + glob.glob(os.path.join(EXT, "rooms", "*.json")):
                with open(f, encoding="utf-8") as h:
                    Diff.words |= set(re.findall(r"[A-Za-z_]\w*", h.read()))

    def feed(self, ln):
        c, _, rest = ln.rstrip("\n").partition(" ")
        if c == "V":
            i, n, v = rest.split(" ")
            self.state[int(i)][1][n] = float(v)
        elif c == "S":
            i, n, v = rest.split(" ", 2)
            self.state[int(i)][1][n] = v
        elif c == "U":
            i, n = rest.split(" ")
            self.state[int(i)][1].pop(n, None)
        elif c == "I":
            i, o = rest.split(" ")
            self.state[int(i)] = (int(o), {})
        elif c == "O":
            self.order = [int(x) for x in rest.split()]
        elif c == "F":
            self.head = tuple(int(x) for x in rest.split())

    def name(self, i):
        return self.e.objects[int(i.object_index)]["name"]

    def value(self, i, n):
        if n in INSTANCE_VARS:
            if n.startswith("bbox_"):
                return self.e.bbox(i)[("left", "top", "right", "bottom").index(n[5:])]
            return getattr(i, n)
        if n in ("alarm0", "alarm1", "alarm2"):
            return i.alarm[int(n[5])]
        return i.u.get(n)

    def check(self):
        """→ список розбіжностей поточного кадру"""
        e, bad = self.e, []
        _, room, seed = self.head
        if e.room != room:
            bad.append(("кімната", e.room_names[e.room], e.room_names[room]))
        if e.seed != seed:
            bad.append(("зерно", e.seed, seed))
        live = [i for i in e.main if not i.dead]
        mine = [int(i.id) for i in live]
        if mine != self.order:
            a, b, names = set(mine), set(self.order), {int(i.id): self.name(i) for i in live}
            if a != b:
                bad.append(("список", "лише в еталоні", [(k, names[k]) for k in mine if k not in b][:4], "лише в рушії",
                            [(k, e.objects[self.state[k][0]]["name"]) for k in self.order if k not in a][:4]))
            else:
                bad.append(("порядок списку", [(x, names[x], names[y]) for x, y in zip(mine, self.order) if x != y][:3]))
        for i in live:
            q = self.state.get(int(i.id))
            for n, v in (q[1].items() if q else ()):
                if n not in INSTANCE_VARS and n not in Diff.words and not n.startswith("alarm"):
                    self.extra.add(n)
                    continue
                self.values += 1
                w = self.value(i, n)
                if v == w or (self.name(i), n) in self.known:
                    continue
                if w is None or isinstance(v, str) or isinstance(w, str) or abs(v - w) > self.eps * max(1, abs(v)):
                    bad.append((self.name(i), int(i.id), n, "еталон", w, "рушій", v))
        return bad


def compare(exe, rows, gset=GLOBALS, save=None, mutate=None):
    """→ (розбіжності, кадр, Diff). rows — ввід; mutate(e) — навмисне зіпсувати еталон (перевірка самої звірки)"""
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, f"in_{os.getpid()}.txt")
    with open(path, "w") as f:
        f.writelines(" ".join(map(str, r)) + "\n" for r in rows)
    e = engine(save)
    if mutate:
        mutate(e)
    d = Diff(e)
    k, bad = 0, []
    p = subprocess.Popen([exe, str(len(rows)), path] + [f"{n}={v}" for n, v in gset.items()] + (["@" + save] if save else []),
                         cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, encoding="latin1")
    try:
        for ln in p.stdout:
            if ln[0] == "F" and d.head is not None:
                bad = d.check()
                if bad or e.ended:
                    break
                apply(e, k, rows[k], gset)
                k += 1
            d.feed(ln)
        else:
            if p.wait() != 0:
                bad = [("рушій завершився з кодом", p.returncode)]
            elif not e.ended:
                bad = d.check()
    finally:
        p.kill()
        p.stdout.close()
        p.wait()
    os.remove(path)
    return bad, k, d


# ---------------------------------------------------------------- усі кімнати

def cover_start(lines, total):
    """sys.monitoring: які рядки скомпільованого GML виконались"""
    m, plain = sys.monitoring, Engine.compile
    if m.get_tool(3) is None:
        m.use_tool_id(3, "refcmp")
    m.register_callback(3, m.events.LINE, lambda code, n: (lines.add((code.co_filename, n)), m.DISABLE)[1])
    m.restart_events()

    def compile_(self, src, name):
        f = plain(self, src, name)
        total[name] = len({n for _, _, n in f.__code__.co_lines() if n})
        m.set_local_events(3, f.__code__, m.events.LINE)
        return f
    Engine.compile = compile_
    return plain


def job(a):
    exe, room, name, bot, frames, save, cover, *more = a
    lines, total, plain = set(), {}, Engine.compile
    try:
        gset = {**GLOBALS, "maskindex": float((bot * 7 + room) % 26), "maskon": 1.0}
        rows = play(frames, bot * 1000 + room, room, gset, save, *more)
        if cover:
            plain = cover_start(lines, total)
        bad, k, d = compare(exe, rows, gset, save)
        if bad:
            with open(os.path.join(OUT, f"{room}_{bot}.txt"), "w") as f:
                f.writelines(" ".join(map(str, r)) + "\n" for r in rows)
        return room, name, bot, bad[:8], k, d.values, d.e.errors[:3], sorted(Vars.unset), lines, total
    except Exception:
        return room, name, bot, [("виняток", traceback.format_exc()[-900:])], 0, 0, [], [], lines, total
    finally:
        Engine.compile = plain


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("rooms", nargs="*")
    ap.add_argument("--frames", type=int, default=4000)
    ap.add_argument("--bots", default="1")
    ap.add_argument("--save")
    ap.add_argument("--rewind", type=int, default=0, help="бот знає босів і після смерті відмотує стан (не більше стількох разів)")
    ap.add_argument("-j", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    ap.add_argument("--cover", nargs="?", const="")
    a = ap.parse_args()
    exe = build()
    with open(os.path.join(EXT, "ids.json"), encoding="utf-8") as f:
        ids = json.load(f)
    rooms = [(k, n) for k, n in enumerate(ids["rooms"]) if n and (not a.rooms or n in a.rooms or str(k) in a.rooms)]
    save = os.path.abspath(a.save) if a.save else None
    jobs = [(exe, k, n, int(b), a.frames, save, a.cover is not None, a.rewind) for k, n in rooms for b in a.bots.split(",")]
    ok = frames = values = 0
    lines, total, groups = set(), {}, collections.OrderedDict()
    with ProcessPoolExecutor(a.j) as ex:
        for room, name, bot, bad, k, v, errors, unset, ln, tot in ex.map(job, jobs):
            frames, values = frames + k, values + v
            lines |= ln
            total.update(tot)
            if bad:
                x = bad[0]
                key = str(errors[0][2:]) if errors else f"{x[0]} {x[2]}" if len(x) == 7 else str(x[0])
                groups.setdefault(key, []).append((f"{name} #{room} бот {bot} кадр {k}", bad, unset))
            else:
                ok += 1
    print(f"прогонів {len(jobs)}, збіглося {ok}, розбіжних {len(jobs) - ok}; кадрів {frames}, звірених значень {values}")
    for key, v in groups.items():
        print(f"## {key} — {len(v)}: {'; '.join(x[0] for x in v[:4])}")
        for x in v[0][1][:5]:
            print("    ", *(str(y)[:150] for y in x))
    if a.cover is not None:
        hit = collections.Counter(n for n, _ in lines)
        print(f"виконано рядків GML: {len(lines)} з {sum(total.values())} у {len(total)} фрагментах, які викликались")
        rows = sorted(((total[n] - hit[n], n) for n in total if hit[n] < total[n] and re.search(a.cover, n)), reverse=True)
        print("найбільше невиконаного:", ", ".join(f"{n} {hit[n]}/{total[n]}" for _, n in rows[:50]))
        never = [n for n in ids["scripts"] if n and "script " + n not in total and re.search(a.cover, n)]
        print(f"скриптів не викликано {len(never)}:", " ".join(never)[:3000])
    return 1 if len(jobs) - ok else 0


if __name__ == "__main__":
    sys.exit(main())
