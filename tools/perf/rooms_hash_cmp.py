#!/usr/bin/env python3
"""Хеші стану в усіх кімнатах: стара збірка проти build/pc/hm_headless.

    python3 -I tools/perf/rooms_hash_cmp.py СТАРИЙ_hm_headless [--jobs N]

Маршрути — tools/all_rooms.py (переходи між поверхами кодом гри); кожна кімната — двічі: звичайно і з завантаженням
чекпойнта кожні 90 кадрів від 700-го. Порівнюються хеші кожного 30-го кадру й помилки рантайму. Код виходу 1 — розбіжність.
"""
import argparse
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
import all_rooms  # noqa: E402


def run(exe, chain, extra):
    cmd = all_rooms.command(chain, 900 + (len(chain) - 1) * all_rooms.CARRY_GAP)
    p = subprocess.run([exe] + cmd[1:] + ["--hash-every", "30"] + extra, cwd=ROOT, capture_output=True, text=True, timeout=600)
    return p.returncode, [ln for ln in (p.stdout + p.stderr).splitlines() if "shash" in ln or "ERROR" in ln]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("old")
    ap.add_argument("--jobs", type=int, default=4)
    a = ap.parse_args()
    old, new = os.path.abspath(a.old), os.path.join(ROOT, "build", "pc", "hm_headless")
    jobs = [(room, chain, extra) for room, chain in sorted(all_rooms.chains().items())
            for extra in ([], ["--load-every", "90:700"])]

    def job(j):
        room, chain, extra = j
        x, y = run(old, chain, extra), run(new, chain, extra)
        return all_rooms.label(room), len(x[1]), x == y and x[1] != [], extra

    with ThreadPoolExecutor(a.jobs) as ex:
        res = list(ex.map(job, jobs))
    bad = [(r[0], r[3]) for r in res if not r[2]]
    print(f"прогонів {len(res)}, рядків {sum(r[1] for r in res)}, розбіжних {len(bad)} {bad[:8] if bad else ''}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
