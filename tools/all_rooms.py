#!/usr/bin/env python3
"""Прогін усіх кімнат гри в build/pc/hm_headless (R1.8.4): без падінь, без зависань, помилки рантайму — лише дозволені.

    python3 -I tools/all_rooms.py [--frames 900] [--jobs 16] [--room ІМ'Я ...] [--layout exe] [--show]

Кімнати-«поверхи» не мають власного гравця: у грі гравець приходить persistent-інстансом через вихід попереднього
поверху (objTransitioner / objTeleporter / …, змінна nextroom). Для них будується ланцюжок від найближчої кімнати з
гравцем: --goto у неї, далі --carry по виходах (див. main_headless.c: carry). Граф виходів — з даних кімнат
(код створення інстанса: nextroom=room_next(room) / room_previous(room) / rmІМ'Я).

Дозволені помилки — ALLOWED: (об'єкт-власник події, текст) → пояснення з доказом. Усе інше — провал.
"""

import argparse
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXTRACTED = os.path.join(ROOT, "build", "extracted")
EXE = os.path.join(ROOT, "build", "pc", "hm_headless")

GOTO_FRAME = 340      # після заставок і меню (як у решті сценаріїв)
CARRY_GAP = 120       # кадрів між переходами: ліфт інструмента чекає 40 (main_headless.c: LIFT_WAIT) + затемнення
EXIT_OBJECTS = ("objTransitioner", "objTeleporter", "objElevator", "objHospitalElevator")
PLAYERS = ("objPlayerMouse", "objPlayerMouseHouse", "objPlayerBiker", "objPlayerBikerHouse", "objPlayerHospital")

# Дозволені помилки рантайму — кожна з доказом, який перевіряє verify_allowed() за GML гри (build/extracted).
# kind = "entry": кімнату гра відкриває лише з коду, що перед тим задає глобальну змінну; прямий --goto її не задає.
#   Доказ: global.<var> присвоюється хоча б в одному з set_by; кімнату згадує хоча б один з entered_from; власник
#   помилки сам цю змінну не присвоює (у GML «=» в умові — порівняння, див. assigns()).
# kind = "unreachable": кімнату гра не відкриває ніколи. Доказ: ім'я кімнати не згадується в GML, жоден вихід
#   (nextroom) у неї не веде, у попередній за порядком кімнаті немає об'єктів з room_next / room_goto_next.
# kind = "consequence": друга помилка того самого рядка коду після першої (рантайм після помилки повертає 0).
#   Доказ: у кожній кімнаті з цією помилкою є й помилка-причина (перевіряє тест на результатах прогону).
ALLOWED = [
    {"kind": "entry", "rooms": ["rmChapter"], "owner": "objLevelTitle", "globals": ["title", "pretitle"],
     "set_by": ["objTitle", "scrGetRoom", "scrGetSequence", "objLevelSelect"],
     "entered_from": ["objTitle", "objPlayerCarEnter", "objLevelSelect"],
     "why": "заставка розділу: назву задає меню / вибір рівня / попередній рівень перед переходом"},
    {"kind": "entry", "rooms": ["rmMCChapter"], "owner": "objMCLevelTitle", "globals": ["title", "pretitle"],
     "set_by": ["scrGetRoom", "objLevelSelect"], "entered_from": ["objHouse", "objLevelSelect"],
     "why": "заставка розділу Байкера"},
    {"kind": "entry", "rooms": ["rmHospitalTitle"], "owner": "objHospitalTitle", "globals": ["title", "pretitle"],
     "set_by": ["objDreamPlayer", "objLevelSelect"], "entered_from": ["objDreamPlayer", "objLevelSelect"],
     "why": "заставка лікарні"},
    {"kind": "entry", "rooms": ["rmScore", "rmScoreDetails"], "owner": "objScoreDetails", "globals": ["title"],
     "set_by": ["objTitle", "scrGetRoom"], "entered_from": ["scrCarNextRoom", "objScoreStats"],
     "why": "екран рахунку після рівня: level=global.title"},
    {"kind": "entry", "rooms": ["rmScore"], "owner": "objScoreStats", "globals": ["title"],
     "set_by": ["objTitle", "scrGetRoom"], "entered_from": ["scrCarNextRoom"], "why": "екран рахунку після рівня"},
    {"kind": "consequence", "rooms": ["rmScore", "rmScoreDetails"], "owner": "objScoreDetails",
     "text": "wrong type of arguments to +", "cause": ("objScoreDetails", "unknown global variable title"),
     "why": "level=global.title (незадана → 0), далі \"LEVEL: \"+'\"'+level — рядок + число"},
    {"kind": "entry", "rooms": ["rmUnlock"], "owner": "objMaskUnlock", "globals": ["lastgrade", "newguns", "newmask"],
     "set_by": ["objScoreDetails", "objBikeEnding", "objPlayerBiker"], "entered_from": ["objScoreDetails", "objBikeEnding"],
     "why": "розблокування після рахунку: оцінку й нові маски / зброю задає рівень"},
    {"kind": "entry", "rooms": ["rmWeaponUnlock"], "owner": "objWeaponUnlock", "globals": ["newguns"],
     "set_by": ["objMaskUnlock", "objScoreStats"], "entered_from": ["objMaskUnlock", "objScoreDetails"],
     "why": "розблокування зброї після масок"},
    {"kind": "entry", "rooms": ["rmPause"], "owner": "objPause", "globals": ["lastroom", "sprite"],
     "set_by": ["objEffector", "objEffectorHouse"], "entered_from": ["objEffector", "objEffectorHouse"],
     "why": "пауза: кімнату повернення й знімок екрана задає ефектор перед room=rmPause"},
    {"kind": "entry", "rooms": ["rmInterlude"], "owner": "objInterlude", "globals": ["interlude"],
     "set_by": ["objPlayerCarEnter"], "entered_from": ["objPlayerCarEnter"], "why": "інтерлюдія після поїздки"},
    {"kind": "entry", "rooms": ["rmBikeEnding"], "owner": "objBikeEnding", "globals": ["ending"],
     "set_by": ["objJanitor", "objJanitorComputer", "objJanitorNotice"], "entered_from": ["scrGetRoom"],
     "why": "фінал Байкера: варіант задають сцени з прибиральниками"},
    {"kind": "entry", "rooms": ["rmSequence12c"], "owner": "-", "globals": ["playerx", "playery", "playerangle"],
     "set_by": ["objAssassinSitUzi", "scrXboxAssassinRestart"], "entered_from": ["objAssassinSitUzi", "scrXboxAssassinRestart"],
     "why": "код кімнати ставить гравця туди, де він загинув від асасина (рестарт)"},
    {"kind": "unreachable", "rooms": ["room1#122"], "owner": "objSpotlight",
     "texts": ["unknown variable  xlimit1", "unknown variable  xlimit2", "unknown variable  ylimit1",
               "unknown variable  ylimit2"],
     "why": "залишок розробки: три objSpotlight без коду створення (межі задає лише код інстансів у rmHouse3*)"},
    {"kind": "unreachable", "rooms": ["rmNewWeapon"], "owner": "objWeaponUnlock", "texts": ["unknown global variable newguns"],
     "why": "залишок розробки (гра відкриває rmWeaponUnlock)"},
]


def allowed_keys():
    """→ {(кімната, власник, текст): запис ALLOWED}."""
    keys = {}
    for a in ALLOWED:
        texts = a.get("texts") or ([a["text"]] if "text" in a else [f"unknown global variable {g}" for g in a["globals"]])
        for r in a["rooms"]:
            for t in texts:
                keys[(r, a["owner"], t)] = a
    return keys


def _gml_files():
    out = {}
    for sub in ("objects", "scripts"):
        d = os.path.join(EXTRACTED, sub)
        for f in os.listdir(d):
            if f.endswith(".gml"):
                with open(os.path.join(d, f), encoding="utf-8") as fh:
                    out[f[:-4]] = fh.read()
    return out


_COND_PREV = re.compile(r"(\bif|\bwhile|\buntil|\breturn|\band|\bor|\bxor|\bnot|&&|\|\||[(,=<>!+\-*/])\s*$")


def assigns(text, var):
    """Чи є в GML присвоєння global.<var> (зокрема елемента масиву або +=): у GML «=» в умові — порівняння, тож
    перед global.<var> не має стояти if / while / and / ( / оператор."""
    for m in re.finditer(r"global\." + var + r"\s*(\[[^\]\n]*\])?\s*\+?=(?!=)", text):
        line_start = text.rfind("\n", 0, m.start()) + 1
        if not _COND_PREV.search(text[line_start:m.start()]):
            return True
    return False


def verify_allowed():
    """Перевіряє докази ALLOWED за GML гри. → список порушень (порожній — усе доведено)."""
    gml = _gml_files()
    rooms, exits, _ = room_graph()
    names = room_names()
    order = load("rooms.json")["room_order"]
    meta = {r["index"]: r for r in load("rooms.json")["rooms"]}
    objs = {o["index"]: o for o in load("objects.json")}
    bad = []
    for a in ALLOWED:
        tag = f"{a['rooms']} {a['owner']}"
        if a["kind"] == "entry":
            for g in a["globals"]:
                if not any(assigns(gml.get(f, ""), g) for f in a["set_by"]):
                    bad.append(f"{tag}: global.{g} не присвоюється в жодному з {a['set_by']}")
                if a["owner"] != "-" and assigns(gml.get(a["owner"], ""), g):
                    bad.append(f"{tag}: {a['owner']} сам присвоює global.{g}")
            for r in a["rooms"]:
                if not any(re.search(r"\b" + r + r"\b", gml.get(f, "")) for f in a["entered_from"]):
                    bad.append(f"{tag}: жоден з {a['entered_from']} не згадує {r}")
        elif a["kind"] == "unreachable":
            for r in a["rooms"]:
                name, idx = (r.split("#") + [None])[:2]
                idx = int(idx) if idx else names.index(name)
                hits = [f for f, t in gml.items() if re.search(r"\b" + name + r"\b", t)]
                if hits:
                    bad.append(f"{tag}: {name} згадується в {hits[:3]}")
                if any(t == idx for lst in exits.values() for t, _ in lst):
                    bad.append(f"{tag}: у {r} веде вихід")
                prev = order[order.index(idx) - 1]
                d = load(f"rooms/{meta[prev]['file']}")
                for inst in d["instances"]:
                    o = inst["object"]
                    while o >= 0:
                        t = gml.get(objs[o]["name"], "")
                        if "room_goto_next" in t or "room_next(" in t:
                            bad.append(f"{tag}: попередня кімната {names[prev]} має {objs[o]['name']} з room_next")
                            break
                        o = objs[o]["parent"]
    return bad


def load(name):
    with open(os.path.join(EXTRACTED, name), encoding="utf-8") as f:
        return json.load(f)


def room_graph():
    """→ (індекси кімнат, {індекс: [(індекс цілі, об'єкт-вихід)]}, індекси кімнат з власним гравцем).
    Кімнати — за індексами: у грі є однойменні (room0, room1 — по дві)."""
    ids = load("ids.json")
    objs = {o["index"]: o for o in load("objects.json")}
    order = load("rooms.json")["room_order"]
    meta = {r["index"]: r for r in load("rooms.json")["rooms"]}
    names = ids["rooms"]
    # керований гравець — об'єкти, які приймає код виходів (objTransitioner / objTeleporter: other.object_index);
    # інші нащадки objPlayer (objHospitalTalk — сценарій розмов катсцени) гравцем не є
    controlled = {ids["objects"].index(n) for n in PLAYERS}

    def is_player(o):
        return o in controlled

    exit_ids = {ids["objects"].index(n) for n in EXIT_OBJECTS}
    exits, has_player = {}, set()
    for idx, name in enumerate(names):
        if not name:
            continue
        d = load(f"rooms/{meta[idx]['file']}")
        pos = order.index(idx) if idx in order else -1
        for inst in d["instances"]:
            if is_player(inst["object"]):
                has_player.add(idx)
            if inst["object"] not in exit_ids:
                continue
            m = re.search(r"nextroom\s*=\s*(room_next|room_previous)\s*\(\s*room\s*\)|nextroom\s*=\s*(rm\w+)",
                          inst.get("creation_code") or "")
            if not m:
                continue
            if m.group(2):
                tgt = names.index(m.group(2)) if m.group(2) in names else None
            elif pos >= 0:
                k = pos + (1 if m.group(1) == "room_next" else -1)
                tgt = order[k] if 0 <= k < len(order) else None
            else:
                tgt = None
            if tgt is not None and tgt != idx:
                exits.setdefault(idx, []).append((tgt, ids["objects"][inst["object"]]))
    return [i for i, n in enumerate(names) if n], exits, has_player


def room_names():
    return load("ids.json")["rooms"]


def chains():
    """→ {кімната: [кімната з гравцем, поверх 2, …, кімната]} для кімнат без гравця, досяжних виходами."""
    rooms, exits, has_player = room_graph()
    best = {r: [r] for r in has_player}
    frontier = sorted(has_player)
    while frontier:
        nxt = []
        for r in frontier:
            for tgt, _ in sorted(exits.get(r, [])):
                if tgt not in best:
                    best[tgt] = best[r] + [tgt]
                    nxt.append(tgt)
        frontier = nxt
    return {r: best.get(r, [r]) for r in rooms}


def command(chain, frames, layout="exe"):
    args = [EXE, str(frames), "--quiet", "--layout", layout, "--autoA", "20", "--goto", f"{GOTO_FRAME}:#{chain[0]}"]
    for k, r in enumerate(chain[1:], 1):
        args += ["--carry", f"{GOTO_FRAME + 60 + (k - 1) * CARRY_GAP}:#{r}"]
    return args


ERR_RE = re.compile(r"^\[gm\] ERROR \(frame (\d+), room (\w+), ([\w-]+) ev [\d/]+\): (.*)$")


def run_room(room, chain, frames, timeout=120, layout="exe"):
    """room, chain — індекси кімнат; у результаті — імена з індексом для однойменних."""
    frames = frames + (len(chain) - 1) * CARRY_GAP
    try:
        p = subprocess.run(command(chain, frames, layout), cwd=ROOT, capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return {"room": label(room), "chain": [label(c) for c in chain], "status": "timeout", "errors": [], "final": None}
    errors = []
    for ln in p.stderr.splitlines():
        m = ERR_RE.match(ln)
        if m:
            errors.append((int(m.group(1)), m.group(2), m.group(3), m.group(4).strip()))
    final = re.search(r"\[pc\] done: \d+ frames, room (\w+)", p.stdout)
    visited = [int(i) for i in re.findall(r"\[pc\] frame \d+: room (\d+) ", p.stdout)]
    carried = re.findall(r"\[pc\] carry: (\w+) via (\S+)", p.stdout)
    return {"room": label(room), "chain": [label(c) for c in chain],
            "status": "ok" if p.returncode == 0 else f"rc={p.returncode}",
            "errors": errors, "final": final.group(1) if final else None, "carried": carried,
            "reached": room in visited}


_NAMES = None


def label(idx):
    global _NAMES
    if _NAMES is None:
        _NAMES = room_names()
    n = _NAMES[idx]
    return n if _NAMES.count(n) == 1 else f"{n}#{idx}"


def run_all(frames=900, jobs=os.cpu_count() or 4, only=None, layout="exe"):
    ch = chains()
    rooms = [r for r in sorted(ch) if not only or label(r) in only or room_names()[r] in only]
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        return list(ex.map(lambda r: run_room(r, ch[r], frames, layout=layout), rooms))


def unexpected(res):
    """Помилки без дозволу. Дозвіл шукається для кімнати, де помилка сталась, а не для цілі ланцюжка."""
    keys = allowed_keys()
    target = res["room"].split("#")[0]
    return [e for e in res["errors"] if (res["room"] if e[1] == target else e[1], e[2], e[3]) not in keys]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--frames", type=int, default=900)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--room", nargs="*")
    ap.add_argument("--layout", choices=("exe", "ps"), default="ps", help="ps: the game as on the console, with everything from Updated; exe: the 2012 rules")
    ap.add_argument("--show", action="store_true", help="зведення всіх помилок, зокрема дозволених")
    a = ap.parse_args()
    proof = verify_allowed()
    for p in proof:
        print("PROOF FAIL", p)
    results = run_all(a.frames, a.jobs, set(a.room) if a.room else None, a.layout)
    bad = len(proof)
    summary = {}
    for r in results:
        for e in r["errors"]:
            summary.setdefault((e[2], e[3]), set()).add(r["room"])
        u = unexpected(r)
        if not r.get("reached"):
            bad += 1
            print(f"FAIL {r['room']} [{' > '.join(r['chain'])}]: room not reached")
        elif r["status"] != "ok" or u:
            bad += 1
            print(f"FAIL {r['room']} [{' > '.join(r['chain'])}] {r['status']}: "
                  + "; ".join(sorted({f'{e[2]}: {e[3]}' for e in u})))
    if a.show:
        for (owner, text), rooms in sorted(summary.items(), key=lambda kv: -len(kv[1])):
            keys = allowed_keys()
            tag = "allowed" if all((r, owner, text) in keys for r in rooms) else "UNEXPECTED"
            print(f"{tag:10} {len(rooms):3} rooms  {owner}: {text}  [{', '.join(sorted(rooms)[:4])}…]")
    print(f"rooms {len(results)}, failed {bad}, carried {sum(len(r['chain']) > 1 for r in results)}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
