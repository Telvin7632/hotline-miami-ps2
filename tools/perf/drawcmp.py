#!/usr/bin/env python3
"""Стан гри й потік викликів малювання двох дерев коду: python3 -I tools/perf/drawcmp.py СТАРЕ_ДЕРЕВО [НОВЕ_ДЕРЕВО]

Дерево — корінь репозиторію або git worktree зі зібраним build/pc/hm_headless і build/game (нове — типово поточне).
Для кожного збирається hm_headless, у якому plat_null.c додає аргументи й вершини кожного виклику малювання до хешу
(варіант файла робиться тут із plat_null.c того самого дерева). Далі — усі кімнати двома варіантами вводу й усі записи з
build/ps2link/rec: хеші стану, хеші малювання й помилки рантайму мають збігтися. ≈ 1 хв.
Стан гри малювання не охоплює: так 2026-12-21 знайдено зниклий текст туторіалу. Код виходу: 0 — однаково, 1 — ні."""
import glob
import json
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HEAD = """#include <stdio.h>
static unsigned long long H = 1469598103934665603ull; static unsigned long NC;
static void hb(const void *p, unsigned n) { const unsigned char *c = p; while (n--) { H ^= *c++; H *= 1099511628211ull; } NC++; }
#define HI(x) do { int t_ = (int)(x); hb(&t_, 4); } while (0)
#define HR(x) do { gm_real t_ = (x); hb(&t_, sizeof t_); } while (0)
static void hv(const GMVert *v, int n) { while (n-- > 0) { hb(v, sizeof *v); v++; } }
#define MAX_SURF 64"""
EDITS = [
    ("#define MAX_SURF 64", HEAD),
    ("(void)kind; (void)index; (void)frame; (void)q; return 0;", "HI(1); HI(kind); HI(index); HI(frame); hv(q, 4); return 0;"),
    ("(void)kind; (void)index; (void)frame; (void)v; (void)n;", "HI(2); HI(kind); HI(index); HI(frame); hv(v, n);"),
    ("void plat_draw_color_tris(const GMVert *v, int n) { (void)v; (void)n; }", "void plat_draw_color_tris(const GMVert *v, int n) { HI(3); hv(v, n); }"),
    ("void plat_draw_lines(const GMVert *v, int n) { (void)v; (void)n; }", "void plat_draw_lines(const GMVert *v, int n) { HI(4); hv(v, n); }"),
    ("(void)sx; (void)sy; (void)sw; (void)sh; (void)a; (void)px; (void)py; (void)pw; (void)ph;",
     "HI(5); HI(sx); HI(sy); HI(sw); HI(sh); HR(a); HI(px); HI(py); HI(pw); HI(ph);"),
    ("(void)x; (void)y; (void)w; (void)h; (void)a; }", "HI(6); HR(x); HR(y); HR(w); HR(h); HR(a); }"),
    ("{ (void)c; (void)a; }", "{ HI(7); HI(c); HR(a); }"), ("{ (void)s; (void)d; }", "{ HI(8); HI(s); HI(d); }"),
    ("{ (void)e; (void)c; }", "{ HI(9); HI(e); HI(c); }"),
    ("void plat_surface_target(int id) { (void)id; }", "void plat_surface_target(int id) { HI(10); HI(id); }"),
    ("void plat_frame_end(void) {}", 'void plat_frame_end(void) { static long n; if (++n % 10 == 0) printf("shash draw n=%ld h=%016llx calls=%lu\\n", n, H, NC); }'),
]
MOVE = ("A@320,LX=25000@400-520,LY=30000@520-640,X@450,X@470,RT=255@500-560,LX=-25000@640-800,LY=-30000@800-960,X@700,"
        "RT=255@820-900,A@1000,LX=20000@1000-1200")


def build(tree, tmp, tag):
    with open(os.path.join(tree, "src", "platform", "pc", "plat_null.c"), encoding="utf-8") as f:
        s = f.read()
    for a, b in EDITS:
        if a not in s:
            sys.exit(f"{tree}: plat_null.c змінився — немає рядка {a!r}; оновити EDITS")
        s = s.replace(a, b, 1)
    c, o, exe = (os.path.join(tmp, f"{tag}{x}") for x in (".c", ".o", ""))
    with open(c, "w", encoding="utf-8") as f:
        f.write(s)
    subprocess.run(["gcc", "-std=gnu99", "-O1", "-DGM_INST_INLINE", "-Isrc/gm", "-Isrc/platform/pc", "-Ibuild/game", "-c", c, "-o", o],
                   cwd=tree, check=True)
    null = "build/pc/src/platform/pc/plat_null.o"
    out = subprocess.run(["make", "-f", "Makefile.pc", "-n", "-W", null, "build/pc/hm_headless"], cwd=tree, capture_output=True, text=True).stdout
    link = [ln for ln in out.splitlines() if "-o build/pc/hm_headless " in ln][-1].split()
    subprocess.run([o if x == null else exe if x == "build/pc/hm_headless" else x for x in link], cwd=tree, check=True)
    return exe


def last_frame(path):
    e = 0
    with open(path, errors="replace") as f:
        for ln in f:
            if ln[:2] in ("E ", "P ", "K ") and ln.split()[1].lstrip("-").isdigit():
                e = max(e, int(ln.split()[1]))
    return min(e, 60000)


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    trees = [os.path.abspath(x) for x in (sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else ROOT)]
    with open(os.path.join(ROOT, "build", "extracted", "ids.json"), encoding="utf-8") as f:
        rooms = len(json.load(f)["rooms"])
    jobs = []
    for i in range(rooms):
        jobs.append((f"кімната {i}, стоїть", ["1100", "--seed", "0", "--autoA", "20", "--goto", f"340:#{i}", "--hash-every", "10"]))
        jobs.append((f"кімната {i}, рух", ["1500", "--seed", "7", "--goto", f"340:#{i}", "--hash-every", "10", "--press", MOVE]))
    for r in sorted(glob.glob(os.path.join(ROOT, "build", "ps2link", "rec", "*.rec"))):
        a = [str(last_frame(r)), "--replay", r, "--hash-every", "30"]
        if os.path.isfile(r[:-4] + ".start.dat"):
            a += ["--save", r[:-4] + ".start.dat"]   # з --replay — лише читання
        jobs.append((f"запис {os.path.basename(r)}", a))
    with tempfile.TemporaryDirectory(prefix="hm_drawcmp_") as tmp:
        exes = [build(t, tmp, x) for t, x in zip(trees, "ab")]

        def run(job):
            res = []
            for exe in exes:
                p = subprocess.run([exe, *job[1], "--quiet"], cwd=ROOT, capture_output=True, text=True, errors="replace", timeout=600)
                out = (p.stdout + p.stderr).splitlines()
                res.append((p.returncode, [x for x in out if "shash" in x], sorted(x for x in out if "ERROR" in x)))
            return job[0], res
        bad = hashes = 0
        with ThreadPoolExecutor(max(1, (os.cpu_count() or 4) * 3 // 4)) as ex:
            for name, (a, b) in ex.map(run, jobs):
                hashes += len(a[1])
                if a[:2] != b[:2]:
                    bad += 1
                    print("РІЗНЕ", name, next((x for x, y in zip(a[1], b[1]) if x != y), "кількість хешів або код виходу"))
                elif a[2] != b[2]:   # друк обрізано на 200 рядках, тож інший порядок двох повідомлень теж дає різницю
                    print("помилки рантайму відрізняються (стан і малювання однакові):", name)
    print(f"прогонів {len(jobs)}, хешів {hashes}, розбіжностей {bad}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
