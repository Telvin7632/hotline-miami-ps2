#!/usr/bin/env python3
"""Зведення ABAB (tools/perf/abab.sh): python3 -I tools/perf/abcmp.py ТЕГ

Читає build/ps2link/ТЕГ_СЦЕНА_{A1,B1,A2,B2}.log. Для кожної сцени — середнє ee_avg у ігрових вікнах, різниця B − A,
у скількох вікнах B швидший, шум (A2 − A1) і збіг хешів стану (рядки shash) між усіма прогонами.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WIN = {"od4": (3420, 4740), "metro": (1500, 2580), "house": (480, 1260)}   # вікна бою, без входу в кімнату
RUNS = ("A1", "B1", "A2", "B2")


def load(path):
    """→ ({кадр вікна: ee_avg, мкс}, {кадр: хеш стану})"""
    stat, shash = {}, {}
    with open(path, errors="replace") as f:
        for ln in f:
            m = re.search(r"\[ps2\] stat f=(\d+) ee_avg=(\d+)", ln)
            if m:
                stat[int(m[1])] = int(m[2])
            m = re.search(r"\[ps2\] shash f=(\d+) h=([0-9a-f]+)", ln)
            if m:
                shash[int(m[1])] = m[2]
    return stat, shash


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip())
        return 2
    rc, seen = 0, False
    for scene, (lo, hi) in WIN.items():
        runs = {}
        for r in RUNS:
            p = os.path.join(ROOT, "build", "ps2link", f"{argv[1]}_{scene}_{r}.log")
            if os.path.exists(p):
                runs[r] = load(p)
        if not runs:
            continue
        seen = True
        if len(runs) < 4:
            print(f"{scene}: неповно — є лише {sorted(runs)}")
            rc = 1
            continue
        st = {r: runs[r][0] for r in RUNS}
        frames = sorted(f for f in st["A1"] if lo <= f <= hi and all(f in st[r] for r in RUNS))
        if not frames:
            print(f"{scene}: немає спільних вікон")
            rc = 1
            continue
        d = [((st["B1"][f] + st["B2"][f]) - (st["A1"][f] + st["A2"][f])) / 2 for f in frames]
        a = sum(st["A1"][f] + st["A2"][f] for f in frames) / 2 / len(frames)
        noise = sum(st["A2"][f] - st["A1"][f] for f in frames) / len(frames)
        hashes = [runs[r][1] for r in RUNS]
        common = sorted(set.intersection(*[set(h) for h in hashes]))
        bad = [f for f in common if len({h[f] for h in hashes}) > 1]
        print(f"{scene}: вікон {len(frames)}, A ee_avg {a:.0f} мкс, B−A {sum(d) / len(d):+.1f} мкс, "
              f"B краще в {sum(x < 0 for x in d)}/{len(d)}, шум A2−A1 {noise:+.1f}; "
              f"хешів {len(common)}, розбіжних {len(bad)}" + (f" від f={bad[0]}" if bad else ""))
        if bad:
            rc = 1
    if not seen:
        print(f"немає журналів build/ps2link/{argv[1]}_*.log")
        return 1
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv))
