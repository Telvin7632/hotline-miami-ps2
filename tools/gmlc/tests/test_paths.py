"""Шляхи й сітка mp_grid (src/gm/path_core.c) — за реверсом раннера GM 7.0 (docs/GM7_RUNNER.md, розділи 4 і 7).

    python3 -I -m unittest discover -s tools/gmlc/tests -v

Очікувані значення виведено вручну з опису алгоритму (у коментарях), а для mp_grid_path на випадкових сітках —
з незалежної реалізації опису на Python (ref_grid_path). Збірка в обох режимах дійсних: float (PS2) і double.
"""

import os
import random
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))

PROG = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "path_core.h"

static int n_err;
static void on_err(const char *m) { n_err++; printf("error %s\n", m); }
static int R(gm_real v) { return (int)(v < 0 ? v * 1000 - 0.5f : v * 1000 + 0.5f); }   /* тисячні, з округленням */

static int hits, last[4], hit_ret;
static int hit(void *ud, int x1, int y1, int x2, int y2) {
    (void)ud; hits++; last[0] = x1; last[1] = y1; last[2] = x2; last[3] = y2; return hit_ret;
}

static GMPath *line_path(gm_real len, gm_real spd) {   /* (0,0) → (len,0), відкритий */
    GMPath *p = gm_path_get(gm_path_add());
    gm_path_set_closed(p, 0);
    gm_path_add_point(p, 0, 0, spd);
    gm_path_add_point(p, len, 0, spd);
    return p;
}

static void motion_init(GMPathMotion *m, int id, gm_real speed, int endaction) {
    memset(m, 0, sizeof *m);
    m->index = id; m->speed = speed; m->scale = 1; m->endaction = endaction;
}

int main(void) {
    static char line[32768];   /* великі сітки (до 90 × 90 комірок) — рядок клітинок до 8100 символів */
    gm_path_error_hook = on_err;
    gm_paths_init(1);
    {   /* нумерація й типові значення конструктора раннера (0x4abeec / 0x4aafc0) */
        int a = gm_path_add(), b = gm_path_add();
        GMPath *p = gm_path_get(a);
        printf("ids %d %d slot0 %d\n", a, b, gm_path_get(0) != 0);
        printf("defaults kind=%d closed=%d prec=%d len=%d\n", p->kind, p->closed, p->precision, R(p->length));
        gm_path_set_kind(p, 5); printf("kind5 %d\n", p->kind);
        gm_path_set_kind(p, 1); printf("kind1 %d\n", p->kind);
        gm_path_set_kind(p, 0);
        gm_path_set_precision(p, -3); printf("prec-3 %d\n", p->precision);
        gm_path_set_precision(p, 12); printf("prec12 %d\n", p->precision);
    }
    {   /* точка на шляху: (0,0) → (10,0) → (10,20), відкритий і замкнений */
        GMPath *p = gm_path_get(gm_path_add());
        GMPathPoint q;
        q = gm_path_point_at(p, (gm_real)0.5); printf("empty %d %d %d\n", R(q.x), R(q.y), R(q.speed));
        gm_path_set_closed(p, 0);
        gm_path_add_point(p, 0, 0, 100);
        q = gm_path_point_at(p, (gm_real)0.5); printf("single %d %d len=%d\n", R(q.x), R(q.y), R(p->length));
        gm_path_add_point(p, 10, 0, 50);
        gm_path_add_point(p, 10, 20, 150);
        printf("open len=%d\n", R(p->length));
        q = gm_path_point_at(p, (gm_real)0.5); printf("at0.5 %d %d %d\n", R(q.x), R(q.y), R(q.speed));
        q = gm_path_point_at(p, (gm_real)0.25); printf("at0.25 %d %d %d\n", R(q.x), R(q.y), R(q.speed));
        q = gm_path_point_at(p, -1); printf("at-1 %d %d\n", R(q.x), R(q.y));
        q = gm_path_point_at(p, 2); printf("at2 %d %d\n", R(q.x), R(q.y));
        gm_path_set_closed(p, 1);
        printf("closed len=%d nodes=%d\n", R(p->length), p->nnodes);
        gm_path_reverse(p);
        printf("reversed first %d %d\n", R(p->pts[0].x), R(p->pts[0].y));
    }
    {   /* крок руху: шлях 128 пікселів, path_speed 2 → 1/64 за крок (точно в двійковому) */
        GMPathMotion m;
        gm_real nx = 0, ny = 0;
        int id, r = 0, k;
        line_path(128, 100); id = gm_path_count() - 1;
        motion_init(&m, id, 2, 0);
        r = gm_path_motion_step(&m, &nx, &ny);
        printf("step1 r=%d pos=%d nx=%d ny=%d\n", r, R(m.position), R(nx), R(ny));
        for (k = 2; k <= 70 && !(r & GM_PATH_END); k++) r = gm_path_motion_step(&m, &nx, &ny);
        printf("end0 steps=%d r=%d pos=%d idx=%d nx=%d\n", k - 1, r, R(m.position), m.index, R(nx));
        r = gm_path_motion_step(&m, &nx, &ny); printf("after-end r=%d\n", r);
        /* endaction 1: з початку */
        motion_init(&m, id, 2, 1); m.position = (gm_real)63 / 64;
        r = gm_path_motion_step(&m, &nx, &ny); printf("end1 r=%d pos=%d idx=%d nx=%d\n", r, R(m.position), m.index, R(nx));
        /* endaction 2: з кінця — початок зсувається на (кінець − початок) */
        motion_init(&m, id, 2, 2); m.position = (gm_real)63 / 64;
        r = gm_path_motion_step(&m, &nx, &ny); printf("end2 r=%d pos=%d xs=%d nx=%d\n", r, R(m.position), R(m.xstart), R(nx));
        r = gm_path_motion_step(&m, &nx, &ny); printf("end2b nx=%d\n", R(nx));
        /* endaction 3: розворот */
        motion_init(&m, id, 2, 3); m.position = (gm_real)63 / 64;
        r = gm_path_motion_step(&m, &nx, &ny); printf("end3 r=%d pos=%d spd=%d nx=%d\n", r, R(m.position), R(m.speed), R(nx));
        r = gm_path_motion_step(&m, &nx, &ny); printf("end3b pos=%d nx=%d\n", R(m.position), R(nx));
        /* назад (speed < 0) до початку: позиція ≤ 0 → кінець */
        motion_init(&m, id, -2, 0); m.position = (gm_real)1 / 64;
        r = gm_path_motion_step(&m, &nx, &ny); printf("back r=%d pos=%d idx=%d nx=%d\n", r, R(m.position), m.index, R(nx));
        /* xstart / ystart, scale */
        motion_init(&m, id, 2, 0); m.xstart = 100; m.ystart = 50; m.scale = 2;
        r = gm_path_motion_step(&m, &nx, &ny); printf("scaled pos=%d nx=%d ny=%d\n", R(m.position), R(nx), R(ny));
        /* orientation 90: x' = cos·x + sin·y, y' = cos·y − sin·x (на екрані — проти годинникової) */
        motion_init(&m, id, 2, 0); m.position = (gm_real)31 / 64; m.orientation = 90;
        r = gm_path_motion_step(&m, &nx, &ny); printf("orient90 nx=%d ny=%d\n", R(nx), R(ny));
        /* немає руху: speed 0, неіснуючий шлях, шлях довжини 0 */
        motion_init(&m, id, 0, 0); printf("speed0 %d\n", gm_path_motion_step(&m, &nx, &ny));
        motion_init(&m, -1, 2, 0); printf("noidx %d\n", gm_path_motion_step(&m, &nx, &ny));
        motion_init(&m, 999, 2, 0); printf("nopath %d\n", gm_path_motion_step(&m, &nx, &ny));
        line_path(0, 100); motion_init(&m, gm_path_count() - 1, 2, 0); printf("len0 %d\n", gm_path_motion_step(&m, &nx, &ny));
        /* швидкість точки 50 → половина кроку */
        line_path(128, 50); motion_init(&m, gm_path_count() - 1, 2, 0);
        gm_path_motion_step(&m, &nx, &ny); printf("ptspeed50 nx=%d\n", R(nx));
    }
    {   /* сітка: межі bbox — ціле ділення до нуля, а не floor */
        int g = gm_grid_create(0, 0, 4, 4, 16, 16), k, n = 0;
        GMGrid *G = gm_grid_get(g);
        int g2 = gm_grid_create(0, 0, 1, 1, 16, 16);
        printf("grid ids %d %d\n", g, g2);
        gm_grid_add_bbox(G, -5, -5, -1, -1, 0, hit, 0);
        printf("trunc cell00=%d\n", G->cells[0]);
        gm_grid_add_bbox(G, 20, 20, 40, 40, 0, hit, 0);
        for (k = 0; k < 16; k++) n += G->cells[k] < 0;
        printf("rect marked=%d\n", n);
        G->cells[0] = 0;
        hits = 0; hit_ret = 0;
        gm_grid_add_bbox(G, 0, 0, 15, 15, 1, hit, 0);
        printf("prec miss hits=%d rect=%d,%d,%d,%d cell=%d\n", hits, last[0], last[1], last[2], last[3], G->cells[0]);
        hits = 0; hit_ret = 1;
        gm_grid_add_bbox(G, 17, 17, 40, 40, 1, hit, 0);   /* комірки 1..2 × 1..2 уже зайняті — перевірок немає */
        printf("prec occupied hits=%d\n", hits);
        gm_grid_add_bbox(G, 50, 0, 70, 3, 1, hit, 0);     /* x 3..3 (x1 обрізано до hcells−1), y 0..0 */
        printf("prec hit hits=%d rect=%d,%d,%d,%d cell=%d\n", hits, last[0], last[1], last[2], last[3], G->cells[3 * 4 + 0]);
    }
    /* mp_grid_path: випадки з stdin — «hc vc left top cw ch diag xs ys xg yg клітинки(x·vc+y, '#' — зайнято)» */
    {
        GMPath *p = gm_path_get(gm_path_add());
        while (fgets(line, sizeof line, stdin)) {
            int hc, vc, l, t, cw, ch, d, xs, ys, xg, yg, k, ok, dirty = 0;
            static char cells[16384];
            GMGrid *G;
            if (sscanf(line, "%d %d %d %d %d %d %d %d %d %d %d %16383s", &hc, &vc, &l, &t, &cw, &ch, &d, &xs, &ys,
                       &xg, &yg, cells) != 12) continue;
            G = gm_grid_get(gm_grid_create(l, t, hc, vc, cw, ch));
            for (k = 0; k < hc * vc; k++) G->cells[k] = cells[k] == '#' ? -1 : 0;
            gm_path_clear(p);
            gm_path_set_kind(p, 0);              /* попередній випадок міг лишити kind = 1 (невдача) */
            gm_path_add_point(p, -7, -7, 100);   /* маркер: при невдачі шлях не змінюється */
            p->kind = 1; p->closed = 1;          /* mp_grid_path скидає kind і closed (без перебудови: точок 1) */
            ok = gm_grid_path(G, p, xs, ys, xg, yg, d);
            for (k = 0; k < hc * vc; k++) dirty += G->cells[k] != (cells[k] == '#' ? -1 : 0);
            printf("case %d", ok);
            if (ok) printf(" k%d c%d", p->kind, p->closed);
            for (k = 0; k < p->npts; k++) printf(" %d,%d,%d", R(p->pts[k].x), R(p->pts[k].y), R(p->pts[k].speed));
            printf(" dirty=%d\n", dirty);
        }
    }
    printf("errors %d\n", n_err);
    return 0;
}
"""


def ref_grid_path(hc, vc, left, top, cw, ch, diag, xs, ys, xg, yg, wall):
    """Незалежна реалізація docs/GM7_RUNNER.md, розділ 4. wall[x][y] — зайнято. None — шлях не знайдено."""
    def inside(px, py):
        return left <= px < left + hc * cw and top <= py < top + vc * ch

    def tdiv(a, b):   # ціле ділення до нуля (idiv)
        q = abs(a) // abs(b)
        return q if (a >= 0) == (b >= 0) else -q

    if not inside(xs, ys):
        return None
    sx, sy = tdiv(xs - left, cw), tdiv(ys - top, ch)
    if wall[sx][sy]:
        return None
    if not inside(xg, yg):
        return None
    gx, gy = tdiv(xg - left, cw), tdiv(yg - top, ch)
    if wall[gx][gy]:
        return None
    val = [[-1 if wall[x][y] else 0 for y in range(vc)] for x in range(hc)]

    def free(x, y):
        return 0 <= x < hc and 0 <= y < vc and val[x][y] == 0

    val[sx][sy] = 1
    queue = [(sx, sy)]
    found = False
    while queue:
        x, y = queue.pop(0)
        if (x, y) == (gx, gy):
            found = True
            break
        d = val[x][y] + 1
        f = {(dx, dy): free(x + dx, y + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)}
        order = [(-1, 0, True), (1, 0, True), (0, -1, True), (0, 1, True)]
        if diag:
            order += [(-1, 1, f[(0, 1)] and f[(-1, 0)]), (-1, -1, f[(0, -1)] and f[(-1, 0)]),
                      (1, 1, f[(0, 1)] and f[(1, 0)]), (1, -1, f[(0, -1)] and f[(1, 0)])]
        for dx, dy, cond in order:
            if f[(dx, dy)] and cond:
                val[x + dx][y + dy] = d
                queue.append((x + dx, y + dy))
    if not found:
        return None
    pts = [(xg, yg)]
    x, y = gx, gy
    trace = [(-1, 0), (1, 0), (0, -1), (0, 1)] + ([(-1, 1), (1, 1), (-1, -1), (1, -1)] if diag else [])
    while (x, y) != (sx, sy):
        c = val[x][y]
        for dx, dy in trace:
            nx, ny = x + dx, y + dy
            if 0 <= nx < hc and 0 <= ny < vc and val[nx][ny] == c - 1:
                x, y = nx, ny
                break
        if (x, y) != (sx, sy):
            pts.append((x * cw + left + cw // 2, y * ch + top + ch // 2))
    pts.append((xs, ys))
    return pts[::-1]


def case_line(hc, vc, left, top, cw, ch, diag, xs, ys, xg, yg, wall):
    cells = "".join("#" if wall[x][y] else "." for x in range(hc) for y in range(vc))
    return f"{hc} {vc} {left} {top} {cw} {ch} {diag} {xs} {ys} {xg} {yg} {cells}"


def expect_case(pts):
    if pts is None:
        return "case 0 -7000,-7000,100000 dirty=0"
    return "case 1 k0 c0 " + " ".join(f"{x * 1000},{y * 1000},100000" for x, y in pts) + " dirty=0"


EXPECTED_FIXED = [
    "ids 1 2 slot0 0",                      # 1 порожній слот ресурсу → перший path_add дає 1
    "defaults kind=0 closed=1 prec=4 len=0",
    "kind5 0", "kind1 1", "prec-3 0", "prec12 8",
    "empty 0 0 100000",                     # без вузлів: (0, 0, speed 100)
    "single 0 0 len=0",
    "open len=30000",                       # 10 + 20
    "at0.5 10000 5000 75000",               # d = 15: (10,0) + (0,20)·5/20; speed 50 + (150 − 50)·5/20
    "at0.25 7500 0 62500",                  # d = 7.5: x = 7.5; speed 100 + (50−100)·0.75
    "at-1 0 0", "at2 10000 20000",
    "closed len=52361 nodes=4",             # + повернення √(10² + 20²) = 22.3607
    "reversed first 10000 20000",
    "step1 r=1 pos=16 nx=2000 ny=0",        # 2 / 128 = 0.015625 → R = 16
    "end0 steps=64 r=3 pos=1000 idx=-1 nx=128000",
    "after-end r=0",
    "end1 r=3 pos=0 idx=4 nx=0",            # шлях 4: 1–2 — нумерація, 3 — точки, 4 — line_path
    "end2 r=3 pos=0 xs=128000 nx=128000", "end2b nx=130000",
    "end3 r=3 pos=1000 spd=-2000 nx=128000", "end3b pos=984 nx=126000",
    "back r=3 pos=1000 idx=-1 nx=128000",   # зупинка ставить позицію 1 і при русі назад (раннер)
    "scaled pos=8 nx=102000 ny=50000",      # зсув 2·(100/(100·2))/128 = 1/128; x = 1·2 + 100
    "orient90 nx=0 ny=-64000",
    "speed0 0", "noidx 0", "nopath 0", "len0 0",
    "ptspeed50 nx=1000",
    "grid ids 0 1",
    "trunc cell00=-1",                      # −5 div 16 = 0, −1 div 16 = 0 (не −1, як дав би floor)
    "rect marked=5",                        # (0,0) + 2×2 комірки 1..2
    "prec miss hits=1 rect=0,0,15,15 cell=0",
    "prec occupied hits=0",
    "prec hit hits=1 rect=48,0,63,15 cell=-1",
]


@unittest.skipUnless(shutil.which("gcc"), "gcc not found")
class TestPaths(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        rnd = random.Random(20261116)
        cls.cases = []
        # ручні: обхід стіни без зрізання кута; старт = ціль; поза сіткою; старт у стіні; недосяжна ціль
        w = [[False] * 3 for _ in range(3)]
        w[1][0] = True
        cls.cases.append((3, 3, 0, 0, 16, 16, 1, 3, 5, 30, 20, w))
        cls.cases.append((3, 3, 0, 0, 16, 16, 1, 3, 5, 12, 14, [[False] * 3 for _ in range(3)]))
        cls.cases.append((3, 3, 0, 0, 16, 16, 1, 48, 5, 12, 14, [[False] * 3 for _ in range(3)]))
        cls.cases.append((3, 3, 0, 0, 16, 16, 1, 20, 5, 3, 3, w))
        w2 = [[False] * 3 for _ in range(3)]
        w2[1] = [True, True, True]
        cls.cases.append((3, 3, 0, 0, 16, 16, 1, 3, 5, 40, 40, w2))
        cls.cases.append((5, 5, 0, 0, 16, 16, 1, 8, 8, 72, 72, [[False] * 5 for _ in range(5)]))
        for _ in range(400):
            hc, vc = rnd.randint(1, 14), rnd.randint(1, 14)
            cw, ch = rnd.choice((16, 8, 5)), rnd.choice((16, 8, 7))
            left, top = rnd.randint(-40, 40), rnd.randint(-40, 40)
            dens = rnd.random() * 0.45
            wall = [[rnd.random() < dens for _ in range(vc)] for _ in range(hc)]
            pick = lambda lo, n, c: rnd.randint(lo - 4, lo + n * c + 3)
            cls.cases.append((hc, vc, left, top, cw, ch, rnd.randint(0, 1), pick(left, hc, cw), pick(top, vc, ch),
                              pick(left, hc, cw), pick(top, vc, ch), wall))
        # великі сітки (R1.9.6 п.5: хвиля без ділення — сусіди зсувом індексу, межі раз на комірку): розміри кімнат гри
        rnd = random.Random(20261218)
        for _ in range(40):
            hc, vc = rnd.randint(20, 90), rnd.randint(20, 90)
            cw, ch = rnd.choice((16, 8)), rnd.choice((16, 8))
            dens = rnd.random() * 0.35
            wall = [[rnd.random() < dens for _ in range(vc)] for _ in range(hc)]
            inside = lambda n, c: rnd.randint(0, n * c - 1)
            cls.cases.append((hc, vc, 0, 0, cw, ch, rnd.randint(0, 1), inside(hc, cw), inside(vc, ch),
                              inside(hc, cw), inside(vc, ch), wall))
        stdin ="\n".join(case_line(*c) for c in cls.cases) + "\n"
        cls.tmp = tempfile.mkdtemp(prefix="gm_paths_")
        src = os.path.join(cls.tmp, "t.c")
        with open(src, "w", encoding="utf-8") as f:
            f.write(PROG)
        cls.out = {}
        cls.warn = {}
        for mode, flags in (("float", []), ("double", ["-DGM_REAL_DOUBLE"])):
            exe = os.path.join(cls.tmp, "t_" + mode)
            r = subprocess.run(["gcc", "-std=c99", "-O1", "-Wall", "-Wextra", "-Wno-unused-parameter", *flags,
                                "-I", os.path.join(ROOT, "src", "gm"), src,
                                os.path.join(ROOT, "src", "gm", "path_core.c"),
                                os.path.join(ROOT, "src", "gm", "alloc_log.c"), "-lm", "-o", exe],
                               capture_output=True, text=True)
            if r.returncode != 0:
                raise RuntimeError(r.stderr[:3000])
            cls.warn[mode] = r.stderr
            cls.out[mode] = subprocess.run([exe], input=stdin, capture_output=True, text=True,
                                           timeout=30).stdout.splitlines()

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def test_no_warnings(self):
        for mode in ("float", "double"):
            self.assertEqual(self.warn[mode].strip(), "", mode)

    def test_fixed(self):
        for mode in ("float", "double"):
            got = [ln for ln in self.out[mode] if not ln.startswith("case ")]
            self.assertEqual(got[:len(EXPECTED_FIXED)], EXPECTED_FIXED, mode)
            self.assertEqual(got[len(EXPECTED_FIXED):], ["errors 0"], mode)

    def test_hand_cases(self):
        """Виведено вручну з опису (docs/GM7_RUNNER.md, розділ 4)."""
        want = [
            # стіна (1,0): діагональ (0,0)→(1,1) заборонена (кут), хвиля: (1,1) через (0,1); назад від (1,1)
            # перший сусід зі значенням 2 у порядку (x−1,y) — (0,1), центр (8,24)
            "case 1 k0 c0 3000,5000,100000 8000,24000,100000 30000,20000,100000 dirty=0",
            # старт і ціль в одній комірці: лише передані точки
            "case 1 k0 c0 3000,5000,100000 12000,14000,100000 dirty=0",
            "case 0 -7000,-7000,100000 dirty=0",   # старт x = 48 = left + hcells·cw — поза сіткою
            "case 0 -7000,-7000,100000 dirty=0",   # старт у стіні (1,0)
            "case 0 -7000,-7000,100000 dirty=0",   # стовпчик x = 1 зайнятий — ціль недосяжна
            # відкрита 5×5 з діагоналями: назад від (4,4) — перша з c−1 серед ортогональних немає, діагональ (3,3)
            "case 1 k0 c0 8000,8000,100000 24000,24000,100000 40000,40000,100000 56000,56000,100000 "
            "72000,72000,100000 dirty=0",
        ]
        for mode in ("float", "double"):
            got = [ln for ln in self.out[mode] if ln.startswith("case ")]
            self.assertEqual(got[:len(want)], want, mode)

    def test_random_grids_match_reference(self):
        found = 0
        for mode in ("float", "double"):
            got = [ln for ln in self.out[mode] if ln.startswith("case ")]
            self.assertEqual(len(got), len(self.cases))
            for i, c in enumerate(self.cases):
                ref = ref_grid_path(*c)
                found += ref is not None
                self.assertEqual(got[i], expect_case(ref), f"{mode} case {i}: {case_line(*c)}")
        self.assertGreater(found, 100)   # вибірка справді містить знайдені шляхи


if __name__ == "__main__":
    unittest.main()
