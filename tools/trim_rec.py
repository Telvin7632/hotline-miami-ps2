#!/usr/bin/env python3
"""Вирізає простої із запису вводу (--record, input_record.h): довге меню, екрани рахунку — щоб перемотування --ff не тривало.

    python3 -I tools/trim_rec.py гра.rec                          — кімнати й простої (нічого не пише)
    python3 -I tools/trim_rec.py гра.rec коротка.rec [--min 600]  — вирізати простої від 600 кадрів без зміни вводу
                                 [--cut A-B]                      — лише вказаний проміжок кадрів (можна кілька)
                                 [--upto КІМНАТА_№]               — лише до першого входу в кімнату (далі — без змін)

Просто викинути кадри не можна: гра щокадру бере випадкові числа, і без пропущених вороги поводилися б інакше, ніж бачив
гравець; id нових інстансів теж зсунулися б. Тому зерно й останній id записуються на вході в кожну кімнату (рядок Z), а
склейка задає їх (рядок T) на вході в наступну кімнату. Вирізається лише всередині однієї кімнати; решта стану (таймери меню тощо) з кімнатою зникає.
Чи гра справді та сама, перевіряють хеші: хеш кадру F обрізаного запису = хеш кадру F + вирізане повного (--hash-every 1).
Якщо кімната після склейки почалася не в тому кадрі, відтворення друкує «splice … missed» — такий запис не годиться.
Вирізати простій у рівні не можна — там стан переходить далі; інструмент показує кімнати, вибір — за людиною.
"""
import argparse
import re
import sys

KEEP = 300      # кадрів простою, які лишаються після входу в кімнату чи останнього вводу


def parse(text):
    """(заголовок, [(кадр або None, рядок)])"""
    head, *lines = text.splitlines()
    if not head.startswith("HMREC"):
        raise SystemExit("не запис вводу (HMREC)")
    out = []
    for ln in lines:
        m = re.match(r"[PKMRZTEC] (\d+)\b", ln)
        out.append((int(m.group(1)) if m else None, ln))
    return head, out


def rooms(lines):
    """[(кадр входу, зерно, номер кімнати)]"""
    return [(f, int(ln.split()[2]), int(ln.split()[3])) for f, ln in lines if ln.startswith("Z ")]


def idles(lines, least):
    """Проміжки [a, b) без жодної зміни вводу, цілком усередині однієї кімнати (з наступною кімнатою після них)"""
    zs = [z[0] for z in rooms(lines)]
    marks = sorted({f for f, ln in lines if f is not None and ln[0] in "PKMRZTCB"})
    out = []
    for a, b in zip(marks, marks[1:]):
        a += KEEP   # вступна анімація кімнати: доки вона йде, меню ще не приймає натискань
        if b - a >= least and any(z >= b for z in zs):
            out.append((a, b))
    return out


def trim(text, cuts):
    """Вирізати кадри [a, b) (вихідна нумерація). На вході в кімнату після кожного вирізаного — зерно T."""
    head, lines = parse(text)
    zs = rooms(lines)
    if not zs:
        raise SystemExit("у записі немає рядків Z (зроблено старою збіркою) — вирізати точно не можна")
    cuts = sorted(cuts)
    reseed = set()
    for (a, b), nxt in zip(cuts, cuts[1:] + [(None, None)]):
        if a >= b or (nxt[0] is not None and nxt[0] < b):
            raise SystemExit(f"погані межі {a}-{b}")
        if any(a <= z[0] < b for z in zs):
            raise SystemExit(f"{a}-{b}: усередині змінюється кімната")
        after = [z for z in zs if z[0] >= b]
        if not after:
            raise SystemExit(f"{a}-{b}: далі немає зміни кімнати — нічим відновити зерно")
        reseed.add(after[0][0])
    out = [head]
    for f, ln in lines:
        if f is None:
            out.append(ln)
            continue
        if any(a <= f < b for a, b in cuts):
            if ln[0] in "PKMRCB":
                raise SystemExit(f"кадр {f}: у вирізаному є ввід: {ln}")
            continue
        g = f - sum(b - a for a, b in cuts if b <= f)
        out.append(re.sub(r"^(\w) \d+", lambda m: f"{m.group(1)} {g}", ln))
        if ln[0] == "Z" and f in reseed:
            out.append(f"T {g} {ln.split()[2]} {ln.split()[4]}")
    return "\n".join(out) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("rec")
    ap.add_argument("out", nargs="?")
    ap.add_argument("--min", type=int, default=600)
    ap.add_argument("--cut", action="append", default=[])
    ap.add_argument("--upto", type=int)
    a = ap.parse_args(argv)
    with open(a.rec, encoding="utf-8") as fh:
        text = fh.read()
    _, lines = parse(text)
    zs = rooms(lines)
    cuts = [tuple(map(int, c.split("-"))) for c in a.cut] or idles(lines, a.min)
    if a.upto is not None:
        lim = next((z[0] for z in zs if z[2] == a.upto), None)
        if lim is None:
            raise SystemExit(f"кімнати {a.upto} у записі немає")
        cuts = [c for c in cuts if c[1] <= lim]
    for f, _, room in zs:
        print(f"кадр {f}: кімната {room}")
    for x, y in cuts:
        room = [z[2] for z in zs if z[0] <= x]
        print(f"простій {x}-{y}: {y - x} кадрів, кімната {room[-1] if room else '?'}")
    if a.out:
        new = trim(text, cuts)
        with open(a.out, "w", encoding="utf-8") as fh:
            fh.write(new)
        print(f"{a.out}: вирізано {sum(y - x for x, y in cuts)} кадрів")


if __name__ == "__main__":
    sys.exit(main())
