#!/usr/bin/env python3
"""Конвеєр кадрів (D-92) не міняє картинки: python3 -I tools/perf/aheadcmp.py [сцена …]

Сцени scenecmp.py у hm_gssim: без конвеєра, з ним завжди (--ahead 2), те саме з найпізнішим DMA (--late: пам'ять текстур і тайлів,
звільнену зарано, видно на кадрі) і з увімкненням та вимкненням щокілька кадрів (--ahead 3). Послідовність показаних кадрів (--flip-hash) і хеші стану мають збігтися, помилок
симулятора — 0. Записи боїв автора малюються лише у своїй частині (--raster-from): штампи крові в тайли, які ще читає DMA, —
найнебезпечніше місце конвеєра, у статичних сценах його немає. Код виходу: 0 — однаково, 1 — ні."""
import os
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools", "perf"))
from scenecmp import SCENES  # noqa: E402

REC = os.path.join(ROOT, "build", "ps2link", "rec")
FIGHTS = {"disco2": (4640, 5250, "3"), "disco2i": (4640, 4900, "4"), "play10": (7000, 7300, "4")}
# запис: кадри з малюванням, режим екрана. Запис сам відновлює свій режим (рядок C, D-90) і головніший за --mode: disco2i — копія disco2 з 480i
MODES = {"без": ["--ahead", "0"], "конвеєр": ["--ahead", "2"], "конвеєр, пізнє DMA": ["--ahead", "2", "--late"],
         "перемикання, пізнє DMA": ["--ahead", "3", "--late"]}


def scenes():
    out = {}
    for name, a in SCENES.items():
        a = list(a)
        k = a.index("--frame-hash")
        del a[k:k + 2]
        out[name] = a + ["--flip-hash", "1-99999" if name == "menu" else "330-99999"]
    out["alley"] = ["1720", "--layout", "ps", "--mode", "3", "--replay", os.path.join("tools", "scenarios", "alley_hobo.rec"),
                    "--goto", "900:rmTrainstationEntrance", "--raster-from", "1500", "--flip-hash", "1500-99999"]   # записано в git
    for name, (f0, f1, mode) in FIGHTS.items():
        r = os.path.join(REC, name)
        if os.path.isfile(r + ".rec") and f1:
            out[name] = [str(f1), "--layout", "ps", "--mode", mode, "--replay", r + ".rec", "--save", r + ".start.dat",
                         "--raster-from", str(f0), "--flip-hash", f"{f0}-99999"]
    return out


def run(args):
    t = time.time()
    p = subprocess.run([os.path.join(ROOT, "build", "pc", "hm_gssim"), *args, "--quiet", "--hash-every", "20"], cwd=ROOT,
                       capture_output=True, text=True, errors="replace", timeout=900)
    lines = p.stdout.splitlines()
    err = re.search(r"помилок симулятора (\d+)", p.stdout)
    return ([x.split("h=")[1] for x in lines if "fliphash" in x], [x for x in lines if "shash" in x],
            int(err[1]) if err else -1, p.returncode, time.time() - t)


def main():
    sc = scenes()
    names = sys.argv[1:] or sorted(sc, key=lambda n: n not in FIGHTS and n != "alley")   # найдовші — першими
    bad = shown = 0
    with ThreadPoolExecutor(max(1, (os.cpu_count() or 4) * 3 // 4)) as ex:
        jobs = {(n, m): ex.submit(run, sc[n] + extra) for n in names for m, extra in MODES.items()}
        for n in names:
            base = jobs[n, "без"].result()
            shown += len(base[0])
            for m in list(MODES)[1:]:
                r = jobs[n, m].result()
                # останній кадр із конвеєром ще не показано, коли прогін закінчився
                k = min(len(base[0]), len(r[0]))
                diff = next((i for i in range(k) if base[0][i] != r[0][i]), None)
                ok = diff is None and k >= len(base[0]) - 1 and k > 0 and base[1] == r[1] and r[2] == base[2] and r[3] == base[3] == 0
                if not ok:
                    bad += 1
                    print(f"РІЗНЕ {n} ({m}): перший інший показ {diff}, показів {len(base[0])} / {len(r[0])}, стан {'той самий' if base[1] == r[1] else 'ІНШИЙ'},"
                          f" помилок симулятора {base[2]} / {r[2]}, код {r[3]}")
    print(f"сцен {len(names)}, показаних кадрів {shown}, розбіжностей {bad}; найдовший прогін {max(j.result()[4] for j in jobs.values()):.0f} с")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
