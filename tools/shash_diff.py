#!/usr/bin/env python3
"""Порівняння покадрових хешів стану гри з двох журналів (R1.9.6).

    python3 -I tools/shash_diff.py журнал_A журнал_B

Рядки `shash f=<кадр> h=<хеш>` друкують `hm_headless`, `hm_gssim` і PS2 (`DEBUG=1`) з ключем `--hash-every N`
(префікс `[pc]` / `[gssim]` / `[ps2]` ігнорується). Порівнюються кадри, що є в обох журналах; виводиться кількість
спільних кадрів, перший кадр розбіжності та остання кімната перед ним (за рядками зміни кімнати, якщо є).
Код виходу: 0 — усі спільні кадри збігаються, 1 — є розбіжність, 2 — немає спільних кадрів.
"""

import re
import sys

SHASH = re.compile(r"shash f=(\d+) h=([0-9a-f]+)")
# зміна кімнати: PS2 «room frame=F … name=Н», hm_headless «frame F: room I Н», hm_gssim «кадр F: кімната Н»
ROOM = re.compile(r"room frame=(\d+) id=\d+ name=(\S+)|frame (\d+): room \d+ ([^\s,]+)|кадр (\d+): кімната (\S+)")


def parse(lines):
    """→ ({кадр: хеш}, [(кадр, кімната)])"""
    hashes, rooms = {}, []
    for ln in lines:
        m = SHASH.search(ln)
        if m:
            hashes[int(m.group(1))] = m.group(2)
            continue
        m = ROOM.search(ln)
        if m:
            g = m.groups()
            f, name = (g[0], g[1]) if g[0] else (g[2], g[3]) if g[2] else (g[4], g[5])
            rooms.append((int(f), name))
    return hashes, rooms


def compare(a, b):
    """→ (спільних кадрів, перший кадр розбіжності або None)"""
    common = sorted(set(a) & set(b))
    for f in common:
        if a[f] != b[f]:
            return len(common), f
    return len(common), None


def room_at(rooms, frame):
    name = None
    for f, n in rooms:
        if f <= frame:
            name = n
    return name


def main(argv):
    if len(argv) != 3:
        print(__doc__.strip())
        return 2
    logs = []
    for p in argv[1:]:
        with open(p, encoding="utf-8", errors="replace") as f:
            logs.append(parse(f))
    (ha, ra), (hb, rb) = logs
    n, bad = compare(ha, hb)
    if n == 0:
        print(f"спільних кадрів немає (A: {len(ha)}, B: {len(hb)})")
        return 2
    common = sorted(set(ha) & set(hb))
    if bad is None:
        print(f"збіг: {n} спільних кадрів {common[0]}..{common[-1]} (A: {len(ha)}, B: {len(hb)})")
        return 0
    prev = [f for f in common if f < bad]
    print(f"розбіжність: перший кадр {bad} (A {ha[bad]}, B {hb[bad]}); останній однаковий — "
          f"{prev[-1] if prev else 'немає'}; спільних кадрів {n}; кімната A: {room_at(ra, bad)}, B: {room_at(rb, bad)}")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
