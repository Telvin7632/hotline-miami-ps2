#!/usr/bin/env python3
"""Кадри 13 сцен у симуляторі GS двома збірками: python3 -I tools/perf/scenecmp.py СТАРИЙ_hm_gssim [НОВИЙ_hm_gssim] [сцена …]

Хеш кожного кадру (--frame-hash) має збігтися: зміна в src/platform/ps2 не міняє картинки. Новий — типово
build/pc/hm_gssim. Усі сцени — ≈ 2 хв (16 потоків). Код виходу: 0 — однаково, 1 — ні."""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MOVE = "A@320,LX=25000@400-440,RT=255@430-450,LY=30000@440-470"


def room(name, last=480, mode="3", carry=None):
    a = [str(last + 1), "--seed", "0", "--press", MOVE, "--goto", f"340:{name}", "--mode", mode, "--frame-hash", f"345-{last}"]
    return a + (["--carry", carry] if carry else [])


SCENES = {
    "disco": room("rmHouse3Downstairs", 520, "3", "400:rmHouse3Basement"),
    "disco480": room("rmHouse3Downstairs", 500, "4", "400:rmHouse3Basement"),
    "metro": room("rmTrainstationEntrance"), "hotel480": room("rmHotelEntrance", 470, "4"), "hotel": room("rmHotelEntrance"),
    "apt2": room("rmApartment2Entrance"), "h4right": room("#57"), "police3": room("rmPoliceHQFloor3"),
    "club": room("rmBossClubFloor2"), "swat": room("rmSwatUpstairs"), "dream": room("rmDream1"),
    "tutorial": ["520", "--autoA", "20", "--mode", "4", "--frame-hash", "300-519"],
    "menu": ["420", "--mode", "3", "--frame-hash", "1-419"],
}


def run(exe, scene):
    p = subprocess.run([exe, *SCENES[scene], "--quiet"], cwd=ROOT, capture_output=True, text=True, errors="replace", timeout=900)
    out = p.stdout + p.stderr
    return re.findall(r"fhash f=(\d+) h=(\w+)", out), "помилок симулятора 0" in out


def main():
    args = [a for a in sys.argv[1:] if a not in SCENES]
    names = [a for a in sys.argv[1:] if a in SCENES] or list(SCENES)
    if len(args) not in (1, 2):
        sys.exit(__doc__)
    old, new = os.path.abspath(args[0]), os.path.abspath(args[1]) if len(args) > 1 else os.path.join(ROOT, "build", "pc", "hm_gssim")
    bad = frames = 0
    with ThreadPoolExecutor(max(1, (os.cpu_count() or 4) - 3)) as ex:
        fut = [(n, ex.submit(run, old, n), ex.submit(run, new, n)) for n in names]
        for n, a, b in fut:
            (ha, _), (hb, ok) = a.result(), b.result()
            frames += len(hb)
            diff = [x[0] for x, y in zip(ha, hb) if x != y]
            if diff or not hb or len(ha) != len(hb) or not ok:
                bad += 1
                print("РІЗНЕ", n, f"кадрів {len(diff)} з {len(hb)}, перший {diff[:1]}" if ok else "помилки симулятора")
    print(f"сцен {len(names)}, кадрів {frames}, розбіжностей {bad}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
