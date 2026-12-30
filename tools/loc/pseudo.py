#!/usr/bin/env python3
"""Псевдопереклад для перевірок (R8.7): python3 -I tools/loc/pseudo.py [-o build/loc/pseudo.po] [--longer N]

Кожен рядок — той самий текст українськими літерами (START GAME → СТАРТ ГАМЕ) і, за бажанням, на N % довший: видно, який текст ще не
перекладається, чи є всі літери й де не вистачає місця. Збірка з ним: HM_LANG_PO=build/loc/pseudo.po python3 -I tools/gmlc/pack_data.py -o ТЕКА
"""
import argparse
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from loc import po  # noqa: E402

LAT, CYR = "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "АБЦДЕФГХІЙКЛМНОПЩРСТУВШЖИЗ"
MAP = str.maketrans(LAT + LAT.lower(), CYR + CYR.lower())
FILL = "ЇЄҐЬЮЯЧ"


def pseudo(s, longer):
    parts = re.split(r"(\{[^}]*\})", s)
    out = "".join(p if p.startswith("{") else p.translate(MAP) for p in parts)
    n = len(s) * longer // 100
    return out + "".join(FILL[k % len(FILL)] for k in range(n))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", "--out", default=os.path.join(ROOT, "build/loc/pseudo.po"))
    ap.add_argument("--longer", type=int, default=0)
    a = ap.parse_args()
    with open(os.path.join(ROOT, "build/loc/strings.json"), encoding="utf-8") as f:
        rows = json.load(f)
    with open(a.out, "w", encoding="utf-8") as f:
        f.write(po.dump({r["key"]: pseudo(r["text"], a.longer) for r in rows}, {r["key"]: r["where"] for r in rows}))
    print(f"[loc] → {a.out}: {len(rows)}")


if __name__ == "__main__":
    main()
