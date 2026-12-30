#!/usr/bin/env python3
"""RAM за кімнатами з журналу консолі: python3 -I tools/perf/ramlog.py ЖУРНАЛ (PS2 DEBUG=1, рядки [ps2] stat / ram / stack)

Стовпці: вікон по 60 кадрів, купа зайнято (найменше–найбільше) і арена, текстури, поверхні, збережені кімнати й
чекпойнт, найменший проміжок купа ↔ тайли від старту, відмови (текстури / поверхні / malloc), пік стека. КБ, стек — Б.
"""
import re
import sys


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip())
        return 2
    room, rows, gap, stack = None, [], 0, 0
    print(f"{'кадр кімната':34} {'n':>4} {'купа':>13} {'арена':>6} {'текст':>6} {'повер':>6} {'збер':>5} {'чекп':>5} "
          f"{'проміж':>7} {'відмов':>9} {'стек':>6}")

    def flush():
        if room is None or not rows:
            return
        heap = [int(r.get("heap_kb", 0)) for r in rows]
        last = rows[-1]
        print(f"{room:34} {len(rows):4} {min(heap):6}–{max(heap):<6} {last.get('arena_kb', '-'):>6} {last.get('tex_kb', '-'):>6} "
              f"{max(int(r.get('surf_kb', 0)) for r in rows):6} {last.get('stored_kb', '-'):>5} {last.get('save_kb', '-'):>5} "
              f"{gap:7} {last.get('tex_fail', '-')}/{last.get('surf_fail', '-')}/{last.get('alloc_fail', '-'):<5} {stack:6}")

    with open(argv[1], errors="replace") as f:
        for ln in f:
            m = re.match(r"\[ps2\] room frame=(\d+) id=\d+ name=(\S+)", ln)
            if m:
                flush()
                room, rows = f"{m[1]} {m[2]}", []
                continue
            d = dict(re.findall(r"(\w+)=(-?\d+)", ln))
            if ln.startswith("[ps2] stack f="):
                stack = int(d.get("peak_b", 0))
            elif ln.startswith("[ps2] ram "):
                gap = int(d.get("gap_min_kb", 0))
            elif ln.startswith("[ps2] stat"):
                rows.append(d)
    flush()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
