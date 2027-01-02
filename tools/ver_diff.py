#!/usr/bin/env python3
"""Що змінює у грі версія правил (hm_upd, hm_rec): кожна кімната двічі з тим самим вводом, перший кадр, де стан розійшовся, і чим.

    python3 -I tools/ver_diff.py [СТАРА НОВА] [--seeds 2] [--frames 2400] [--room ІМ'Я ...] [--jobs 12]

Типово — 21 і 22. Ввід випадковий, але однаковий (--press); розкладка ps, як на консолі. Кожну різницю має пояснювати свідома зміна:
так знайшлися б ліфти 1.0 (mask_index у кожному objElevator). Далі першої різниці кімната вже не порівнюється — тому кілька --seeds.
"""
import argparse
import os
import random
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import all_rooms  # noqa: E402

WAY = ((0, -1), (1, -1), (1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1))


def script(seed, f, end):
    r, out = random.Random(seed), []
    while f < end and len(out) < 235:   # script_input.c: 256 записів
        n, (x, y), (ax, ay) = r.randint(25, 90), r.choice(WAY), r.choice(WAY)
        out += [f"{a}={v * 32767}@{f}-{f + n}" for a, v in (("LX", x), ("LY", y), ("RX", ax), ("RY", ay)) if v]
        k = f + r.randint(0, 10)
        out.append(f"{r.choice(('RB', 'RB', 'R2', 'R2', 'LB', 'A'))}@{k}-{k + r.randint(3, 40)}")
        f += n
    return ",".join(out)


def run(chain, seed, frames, ver, *extra):
    start = all_rooms.GOTO_FRAME + 60 + (len(chain) - 1) * all_rooms.CARRY_GAP
    args = all_rooms.command(chain, start + frames, "ps") + ["--seed", str(seed), "--rec-ver", str(ver),
                                                             "--press", script(seed * 1000 + chain[-1], start, start + frames), *extra]
    return subprocess.run(args, cwd=all_rooms.ROOT, capture_output=True, text=True, timeout=600)


def values(text):
    """{(об'єкт, id): {змінна: значення}}"""
    out = {}
    for ln in text.splitlines():
        m = re.match(r"\[vars\] (\w+)(?: id=(\d+))?(.*)", ln)
        if m:
            out.setdefault((m[1], m[2]), {}).update(re.findall(r' (\w+)=("[^"]*"|\S+)', m[3]))
    return out


def job(a):
    chain, seed, frames, vers = a
    p = [run(chain, seed, frames, v, "--hash-every", "1") for v in vers]
    bad = [f"exit code {x.returncode}" for x in p if x.returncode]
    err = [set(re.findall(r"ERROR \(frame \d+, (room .*)", x.stderr)) for x in p]
    bad += [f"new error: {e}" for e in sorted(err[1] - err[0])]
    h = [re.findall(r"shash f=(\d+) h=(\w+)", x.stdout) for x in p]
    f = next((int(x[0]) for x, y in zip(*h) if x != y), None)
    diff = []
    if f is not None:
        x, y = (values(run(chain, seed, f + 2, v, "--dump-vars", str(f + 1)).stdout) for v in vers)
        for k in sorted(set(x) | set(y), key=str):
            if k not in x or k not in y:
                diff.append(f"{k[0]} {'new' if k in y else 'gone'}")
            else:
                diff += [f"{k[0]}.{n} {x[k].get(n)} -> {y[k].get(n)}" for n in sorted(set(x[k]) | set(y[k])) if x[k].get(n) != y[k].get(n)]
    return all_rooms.label(chain[-1]), seed, f, diff, bad, len(h[0])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("versions", nargs="*", type=int, default=[21, 22])
    ap.add_argument("--seeds", type=int, default=2)
    ap.add_argument("--frames", type=int, default=2400)
    ap.add_argument("--room", nargs="*")
    ap.add_argument("--jobs", type=int, default=12)
    a = ap.parse_args()
    ch = all_rooms.chains()
    jobs = [(ch[r], s, a.frames, a.versions) for r in sorted(ch) for s in range(1, a.seeds + 1) if not a.room or all_rooms.label(r) in a.room]
    n = failed = 0
    with ThreadPoolExecutor(a.jobs) as ex:
        for room, seed, f, diff, bad, count in ex.map(job, jobs):
            for b in bad or ([] if count else ["no frames"]):
                failed += 1
                print(f"FAIL {room} seed {seed}: {b}")
            if f is not None:
                n += 1
                print(f"{room} seed {seed} frame {f}: " + "; ".join(diff[:6]) + (f"; … {len(diff)} in all" if len(diff) > 6 else ""))
    print(f"[ver_diff] {a.versions[0]} -> {a.versions[1]}: runs {len(jobs)}, different {n}, failed {failed}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
