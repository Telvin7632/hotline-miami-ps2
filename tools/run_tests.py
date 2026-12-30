#!/usr/bin/env python3
"""Усі тести проєкту паралельно: кожен тест — окремий процес unittest (клас із setUpClass — цілим), до -j процесів одразу.

    python3 -I tools/run_tests.py [-j 8] [підрядок …]     — підрядок відбирає за «файл.Клас.метод»

Набори: tools/gm7dec/tests, tools/gmlc/tests, tools/tests. Код виходу 0 — лише якщо пройшло все; вивід тих, що
впали, друкується повністю. Довгі йдуть першими: тривалість — з минулого разу (build/test_times.json)."""

import argparse
import json
import os
import subprocess
import sys
import time
import unittest
from concurrent.futures import ThreadPoolExecutor, as_completed

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SUITES = ("tools/gm7dec/tests", "tools/gmlc/tests", "tools/tests")
TIMES = os.path.join(ROOT, "build", "test_times.json")


def cases(suite):
    for t in suite:
        if isinstance(t, unittest.TestSuite):
            yield from cases(t)
        else:
            yield t


def collect():
    out = []
    for s in SUITES:
        code = ("import json,sys,unittest\nsys.path.insert(0,%r)\nfrom run_tests import cases\nr=[]\n"
                "for t in cases(unittest.defaultTestLoader.discover('.')):\n"
                " c=type(t); r.append([t.id(), 'setUpClass' in {k for b in c.__mro__[:-2] for k in vars(b)}])\n"
                "print('@@'+json.dumps(r))" % os.path.join(ROOT, "tools"))
        r = subprocess.run([sys.executable, "-I", "-c", "import sys;sys.path.insert(0,'.')\n" + code], cwd=os.path.join(ROOT, s), capture_output=True, text=True)
        line = [x for x in r.stdout.splitlines() if x.startswith("@@")]
        if r.returncode or not line:
            sys.exit(f"{s}: набір не читається\n{r.stdout[-2000:]}{r.stderr[-2000:]}")
        for name, whole in json.loads(line[0][2:]):
            key = (s, name.rsplit(".", 1)[0] if whole else name)
            if key not in out:
                out.append(key)
    return out


def run(key):
    s, name = key
    t = time.time()
    r = subprocess.run([sys.executable, "-I", "-c", "import sys,unittest;sys.path.insert(0,'.');unittest.main(module=None,argv=['t',sys.argv[1]])", name],
                       cwd=os.path.join(ROOT, s), capture_output=True, text=True)
    return key, r.returncode, r.stdout + r.stderr, time.time() - t


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-j", type=int, default=max(2, min(10, (os.cpu_count() or 4) - 4)))
    ap.add_argument("match", nargs="*")
    a = ap.parse_args()
    keys = [k for k in collect() if not a.match or any(m in k[1] for m in a.match)]
    try:
        with open(TIMES, encoding="utf-8") as f:
            times = json.load(f)
    except (OSError, ValueError):
        times = {}
    keys.sort(key=lambda k: -times.get("/".join(k), 1e9))
    t0, bad, skipped = time.time(), [], 0
    with ThreadPoolExecutor(a.j) as ex:
        for f in as_completed([ex.submit(run, k) for k in keys]):
            key, rc, out, dt = f.result()
            times["/".join(key)] = round(dt, 1)
            skipped += "skipped=" in out
            if rc:
                bad.append(key)
                print(f"==== НЕ ПРОЙШОВ {key[0]} {key[1]}\n{out}", flush=True)
    os.makedirs(os.path.dirname(TIMES), exist_ok=True)
    with open(TIMES, "w", encoding="utf-8") as f:
        json.dump(times, f, indent=0)
    slow = sorted(((times["/".join(k)], k[1]) for k in keys), reverse=True)[:3]
    print(f"[tests] запусків {len(keys)}, не пройшло {len(bad)}, з пропусками {skipped}; {time.time() - t0:.0f} с, процесів {a.j}; найдовші: "
          + ", ".join(f"{n} {t:.0f} с" for t, n in slow))
    for k in bad:
        print("  -", *k)
    sys.exit(1 if bad or not keys else 0)


if __name__ == "__main__":
    main()
