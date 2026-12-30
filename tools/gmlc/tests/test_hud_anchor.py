"""Накладка інтерфейсу режиму «ціле 2×» (tools/gmlc/hud_anchor.py, D-80).

1. Накладка лише вставляє виклики hm_*: якщо їх прибрати, лишається GML копії дослівно (вирази гри не змінено).
2. Перенос реплік (draw.c: hud_wrap — сама функція з файлу): кожна репліка гри — до трьох рядків по 300 пікселів.
3. Кадр hm_gssim у режимі 4: плашка очок впритул до правого краю екрана, з відступом гри (8 пікселів світу) згори.
"""
import ctypes
import glob
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(os.path.dirname(HERE))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
EX = os.path.join(ROOT, "build", "extracted")
GSSIM = os.path.join(ROOT, "build", "pc", "hm_gssim")

from gmlc import hud_anchor, updated  # noqa: E402


def strip_overlay(src):
    out = []
    for x in src.replace("\r\n", "\n").split("\n"):
        if x.startswith("var hm_t") and x.count("hm_two(") == 1:   # D-101: переклад у два рядки
            continue
        if x.startswith(("var hm_dx,hm_w; hm_dx=0", "hm_w=string_width(choice[i])+155", "var hm_d; hm_d=0")):   # D-105: довгі пункти паузи; опис маски
            continue
        if re.match(r"hm_(anchor|anchor_text|anchor_fit|anchor_face|anchor_right|fit_scale)\(.*\)$", x) or re.match(r"start_x[+-]=hm_tight\(", x) \
                or re.match(r"(start_x=hm_row_x|draw_y=hm_row_y)\(.*\)$", x) or x == hud_anchor._SUN or x in hud_anchor._PUZZLE.values() or x in hud_anchor._FX.values():
            continue
        x = re.sub(r"hm_line\(([12]),(string_upper\(.*\)),(string_upper\(.*\))\)\)$", lambda m: m[int(m[1]) + 1] + ")", x)
        x = x.replace("room_height/2+draw_y", "room_height/2").replace(' or string_copy(global.parttitle[current],letter+1,1)="#"', "")   # D-101
        x = x.replace("+hm_row_y(hm_t,0)+i*0.5,hm_t,", "+i*0.5,gun[current],").replace("+hm_row_y(hm_t,i)-hm_row_y(hm_t,0)-hm_up", "").replace("-hm_up", "").replace("(hm_t", "(global.title")
        x = re.sub(r"hm_pick\((.*),'\"'\+level\+'\"',12,200-string_width\(\"PLAY STYLE:\"\)\*0\.5\)", r"\1", x)
        x = re.sub(r"^if hm_lang\(\)>0 hm_text_grow\(.*\) else (draw_text_transformed\(.*move\[select\].*)$", r"\1", x)
        x = x.replace("hm_fit_text(credit[current])", "credit[current]").replace("hm_rows(13,11)", "13").replace("hm_two(hint[myhint],1,16,0)", "hint[myhint]").replace("+hm_rows(0,room_width/2-x),", ",")   # назва глав 16–19 — по центру
        x = x.replace("hm_text_lines(", "draw_text(").replace("hm_text_height(creditlist)", "string_height(creditlist)")
        x = x.replace("hm_pause_surf(global.surf1)", "global.surf1")   # D-82: та сама поверхня або її швидка заміна
        x = re.sub(r"^hm_text_grow\((.*),(1\+i\*0\.01)\)$", r"draw_text_transformed(\1,\2,\2,0)", x)   # CONTINUE: шари не ширші за екран
        x = x.replace("hm_base_font(", "draw_set_font(").replace("view_hview[0]-24-hm_y", "view_hview[0]-24").replace(",hm_t)", ",text)")   # D-105
        x = x.replace("hm_w*(1-factor)", "260*(1-factor)").replace("room_width/2-56-hm_dx", "room_width/2-56").replace("/2+29+hm_d", "/2+29").replace("350+hm_over(string_width(mystring),93)-", "350-")
        out.append(x)
    return "\n".join(x for x in out if x.strip())


def plain(src):
    return "\n".join(x for x in src.replace("\r\n", "\n").split("\n") if x.strip())


@unittest.skipUnless(os.path.isdir(EX), "немає build/extracted")
class OverlayTests(unittest.TestCase):
    def test_only_inserts(self):
        with open(os.path.join(EX, "objects.json"), encoding="utf-8") as f:
            objects = json.load(f)
        updated.apply_objects(objects)
        scripts = {}
        for n in hud_anchor.SCRIPTS:
            with open(os.path.join(EX, "scripts", n + ".gml"), encoding="utf-8") as f:
                scripts[n] = f.read()
        before_s = dict(scripts)
        before = {(o["name"], e["type"], k): a["args"][0] for o in objects for e in o["events"]
                  for k, a in enumerate(e["actions"]) if a["kind"] == 7 and a["args"] and (o["name"], e["type"]) in hud_anchor.EVENTS}
        hud_anchor.apply(scripts, objects)
        for n in scripts:
            self.assertNotEqual(scripts[n], before_s[n], n)
            self.assertEqual(strip_overlay(scripts[n]), plain(before_s[n]), n)
        seen = 0
        for o in objects:
            for e in o["events"]:
                for k, a in enumerate(e["actions"]):
                    key = (o["name"], e["type"], k)
                    if key in before:
                        seen += 1
                        self.assertNotEqual(a["args"][0], before[key], key)
                        self.assertEqual(strip_overlay(a["args"][0]), plain(before[key]), key)
        self.assertEqual(seen, len(hud_anchor.EVENTS))

    def test_changed_source_is_an_error(self):
        with self.assertRaises(hud_anchor.HudError):
            hud_anchor.score_story("draw_set_color(c_black)\n")

    def test_menu_labels_are_never_shrunk(self):
        """CONTINUE і досягнення (achieve.c: text_grow): жоден шар не дрібніший за 1 (інакше з літер випадають рядки) і не ширший за екран."""
        with open(os.path.join(ROOT, "src", "gm", "achieve.c"), encoding="utf-8") as f:
            c = f.read()
        a = c.index("static HM_TAIL void text_grow(")
        fn = c[a:c.index("\n}\n", a) + 3].replace("static HM_TAIL ", "")
        with open(os.path.join(EX, "fonts.json"), encoding="utf-8") as f:
            adv = [g[4] for g in next(x for x in json.load(f) if x["name"] == "fntMenu")["glyphs"]]
        src = ("#include <string.h>\n#include <math.h>\ntypedef float gm_real; typedef struct { gm_real r; const char *s; } GMValue; typedef struct GMCtx GMCtx;\n"
               "#define GMLIT(x) x##f\nstatic GMValue gm_num(gm_real r) { GMValue v = { r, 0 }; return v; }\nstatic int gm_round_int(gm_real r) { return (int)lrintf(r); }\n"
               "static const short adv[256] = {" + ",".join(map(str, adv)) + "};\nstatic int s_halign = 1; float g_k, g_x0, g_x1; int g_n;\n"
               "static int width(const char *s) { int w = 0; for (; *s; s++) w += adv[(unsigned char)*s]; return w; }\n"
               "#define gm_tr(s) (s)   /* мова — англійська */\n"
               "GMValue gmt_draw_text_transformed(GMCtx *c, int n, const GMValue *a) { float w = width(a[2].s) * a[3].r, x = a[0].r - (s_halign ? w / 2 : 0);\n"
               "    if (!g_n++ || a[3].r < g_k) g_k = a[3].r; if (a[4].r < g_k) g_k = a[4].r; if (g_n == 1 || x < g_x0) g_x0 = x; if (g_n == 1 || x + w > g_x1) g_x1 = x + w;\n"
               "    (void)c; (void)n; return a[0]; }\nstatic GMValue gmb_draw_set_halign(GMCtx *c, int n, const GMValue *a) { (void)c; (void)n; s_halign = (int)a[0].r; return a[0]; }\n"
               "static void set1(GMValue (*f)(GMCtx *, int, const GMValue *), int v) { GMValue a = gm_num(v); f(0, 1, &a); }\n" + fn)
        with open(os.path.join(EX, "objects", "objLevelSelect.gml"), encoding="utf-8") as f:
            labels = re.findall(r'chapter\[\d+\]="([^"]*)"', f.read())
        self.assertEqual(len(labels), 22)
        labels += ["THESE ARE MY GUNS", "TWO BIRDS WITH", "ANIMALS FIGHTING", "1989"]
        with tempfile.TemporaryDirectory() as t:
            with open(os.path.join(t, "g.c"), "w") as f:
                f.write(src)
            subprocess.run(["gcc", "-shared", "-fPIC", "-O1", "-o", os.path.join(t, "g.so"), os.path.join(t, "g.c"), "-lm"], check=True)
            so = ctypes.CDLL(os.path.join(t, "g.so"))
            val = lambda n: ctypes.c_float.in_dll(so, n).value
            for s in labels:
                for k in range(22):
                    ctypes.c_int.in_dll(so, "g_n").value = 0
                    so.text_grow(ctypes.c_float(200), ctypes.c_float(71), s.encode(), ctypes.c_float(1 + k * 0.01), 320)
                    self.assertGreaterEqual(val("g_k"), 1, (s, k))
                    self.assertGreaterEqual(val("g_x0"), 47, (s, k))      # видно 40…359, поля 8 (піксель — округлення)
                    self.assertLessEqual(val("g_x1"), 353, (s, k))

    def test_part_title_rows(self):
        """Назва частини в перекладі — рядки через «#» (D-101; draw.c: hm_row_x, hm_row_y): кожен посередині, під попереднім; без «#» — як було."""
        with open(os.path.join(ROOT, "src", "gm", "draw.c"), encoding="utf-8") as f:
            c = f.read()
        a = c.index("static HM_TAIL int tight_step(")
        b = c.index("BIT(hm_row_y)")
        src = ("#include <string.h>\ntypedef float gm_real; typedef struct { gm_real r; const char *s; } GMValue; typedef struct GMCtx GMCtx;\n"
               "#define GMLIT(x) x##f\n#define HM_TAIL\n#define UNUSED (void)ctx; (void)argc\n#define INT(k) ((int)argv[k].r)\n#define NUM(k) (argv[k].r)\n#define STR(k) (argv[k].s)\n"
               "#define BIT(n) GMValue gmb_##n(GMCtx *ctx, int argc, const GMValue *argv)\nint crop;\nstatic GMValue gm_num(gm_real r) { GMValue v = { r, 0 }; return v; }\n"
               "static int hud_on(int m[4]) { m[0] = 40; m[2] = 39; return crop; }\nstatic int hud_vis(const int m[4]) { return 399 - m[0] - m[2]; }\n"
               "static GMValue gmb_string_height(GMCtx *c, int n, const GMValue *a) { (void)c; (void)n; (void)a; return gm_num(37); }\n"
               "int hud_width(const char *s) { int w = 0, m = 0; for (; *s; s++) { if (*s == '#') { w = 0; continue; } w += 20 + *s % 13; if (w > m) m = w; } return m; }\n"
               + c[a:c.index("\n}\n", b) + 3] +
               "float row_x(const char *s, int i, float x) { GMValue v[4] = { { 0, s }, { (float)i, 0 }, { x, 0 }, { 200, 0 } }; return gmb_hm_row_x(0, 4, v).r; }\n"
               "float row_y(const char *s, int i) { GMValue v[2] = { { 0, s }, { (float)i, 0 } }; return gmb_hm_row_y(0, 2, v).r; }\n")
        with tempfile.TemporaryDirectory() as t:
            with open(os.path.join(t, "r.c"), "w", encoding="utf-8") as f:
                f.write(src)
            subprocess.run(["gcc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", "-o", os.path.join(t, "r.so"), os.path.join(t, "r.c")], check=True)
            so = ctypes.CDLL(os.path.join(t, "r.so"))
        so.row_x.restype = so.row_y.restype = ctypes.c_float
        so.row_x.argtypes, so.row_y.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_float], [ctypes.c_char_p, ctypes.c_int]
        for crop in (0, 1):
            ctypes.c_int.in_dll(so, "crop").value = crop
            for text, ys in ((b"PART TWO", [0]), (b"CONNECTIONS", [0]), (b"SEVENTH#PART", [-19, 18]), (b"A#BCDEFGHIJKLM", [-19, 18]), (b"ONE#TWO#THREE", [-37, 0, 37])):
                over = so.hud_width(text) - 304
                tight = -(-over // (len(text) - 1)) if crop and over > 0 else 0
                x, seen = 200 - so.hud_width(text) * 0.5 + tight * (len(text) - 1) * 0.5, {}   # як у GML перед циклом
                for i in range(len(text)):   # цикл objPartTitle Draw
                    nx = so.row_x(text, i, x)
                    if b"#" not in text:
                        self.assertEqual(nx, x)
                    x = nx
                    w = so.hud_width(text[i:i + 1]) or 1   # string_width("#") = 1
                    if text[i:i + 1] != b"#":
                        seen.setdefault(so.row_y(text, i), []).append((x, x + w))
                    x += w - tight
                self.assertEqual(list(seen), ys, text)
                for row in seen.values():
                    self.assertAlmostEqual((row[0][0] + row[-1][1]) / 2, 200, delta=0.01, msg=(text, crop))

    def test_every_message_fits(self):
        with open(os.path.join(ROOT, "src", "gm", "draw.c"), encoding="utf-8") as f:
            c = f.read()
        a = c.index("static HM_TAIL int hud_wrap(")
        fn = c[a:c.index("\n}\n", a) + 3].replace("static HM_TAIL ", "")
        with open(os.path.join(EX, "fonts.json"), encoding="utf-8") as f:
            font = next(x for x in json.load(f) if x["name"] == "fntScore")
        adv = [g[4] for g in font["glyphs"]]
        src = ("static const short adv[256] = {" + ",".join(map(str, adv)) + "};\n"
               "int hud_width(const char *s) { int w = 0, m = 0; for (; *s; s++) { if (*s == '#') { w = 0; continue; }\n"
               "    w += adv[(unsigned char)*s]; if (w > m) m = w; } return m; }\n" + fn)
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "w.c")
            with open(p, "w", encoding="utf-8") as f:
                f.write(src)
            subprocess.run(["gcc", "-shared", "-fPIC", "-O1", "-o", p + ".so", p], check=True)
            lib = ctypes.CDLL(p + ".so")
            pairs = []
            for q in glob.glob(os.path.join(EX, "objects", "*.gml")) + glob.glob(os.path.join(EX, "scripts", "*.gml")):
                if "French" in q:
                    continue
                with open(q, encoding="utf-8") as f:
                    t = f.read()
                cur = None
                for m in re.finditer(r'\bline([12])\[[^\]]*\]\s*=\s*"([^"]*)"', t):
                    if m[1] == "1":
                        cur = m[2]
                    elif cur is not None:
                        pairs.append((cur, m[2]))
                        cur = None
            self.assertGreater(len(pairs), 400)
            wrapped = 0
            for x, y in pairs:
                x, y = (s.upper().encode("latin-1", "replace") for s in (x, y))
                if max(lib.hud_width(x), lib.hud_width(y)) <= 300:
                    continue
                wrapped += 1
                s = x + b" " + y if y else x
                out = ctypes.create_string_buffer(len(s) + 1)
                n = lib.hud_wrap(out, s, 300)
                self.assertEqual(out.value.replace(b"#", b" "), s)
                self.assertEqual(n, out.value.count(b"#") + 1)
                self.assertLessEqual(n, 3, s)
                self.assertLessEqual(lib.hud_width(out.value), 300, out.value)
            self.assertGreater(wrapped, 100)


@unittest.skipUnless(os.path.isfile(os.path.join(ROOT, "build", "game", "gm_data.c")), "немає build/game")
class StringGcTests(unittest.TestCase):
    def test_wrapped_lines_survive_failed_gc(self):
        """hud_gc_check.c: перенесені репліки й сусідні рядки гри цілі після збирання, якому забракло пам'яті."""
        r = subprocess.run(["make", "-f", "Makefile.pc", f"-j{os.cpu_count() or 4}", "build/pc/hm_headless"],
                           cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])
        pc = os.path.join(ROOT, "build", "pc")
        src = [os.path.relpath(c, ROOT)[:-2] for d in ("build/game", "src/gm") for c in glob.glob(os.path.join(ROOT, d, "*.c"))]
        src += ["src/platform/pc/" + n for n in ("plat_null", "script_input", "input_record", "debug_carry", "debug_objlog")]
        with tempfile.TemporaryDirectory() as d:
            exe = os.path.join(d, "hud_gc_check")
            r = subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-DGM_INST_INLINE", "-I" + os.path.join(ROOT, "src/gm"),
                                "-I" + os.path.join(ROOT, "build/game"), "-Wl,--wrap=malloc", "-o", exe,
                                os.path.join(HERE, "hud_gc_check.c")] + [os.path.join(pc, s + ".o") for s in src] + ["-lz", "-lm"],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-3000:])
            run = subprocess.run([exe], cwd=ROOT, capture_output=True, text=True, timeout=60)
        m = re.search(r"hudgc n=(\d+) wrapped=(\d+) bad=(\d+)", run.stdout)
        self.assertIsNotNone(m, run.stdout + run.stderr)
        self.assertEqual(int(m[3]), 0, run.stdout)
        self.assertGreater(int(m[2]), 20, run.stdout)


@unittest.skipUnless(os.path.exists(GSSIM), "немає build/pc/hm_gssim (make -f Makefile.pc)")
class FrameTests(unittest.TestCase):
    def score_column(self, mode):
        """→ (розмір кадру, рядки останнього стовпчика екрана, де чорно) у rmTrainstationEntrance"""
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "f.ppm")
            subprocess.run([GSSIM, "421", "--quiet", "--autoA", "20", "--mode", str(mode), "--goto", "340:rmTrainstationEntrance",
                            "--raster-from", "410", "--shot", "420:" + p], cwd=ROOT, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            with open(p, "rb") as f:
                _, size, _, px = f.read().split(b"\n", 3)
        w, h = map(int, size.split())
        return (w, h), [y for y in range(h) if px[3 * (y * w + w - 1):3 * (y * w + w)] == b"\0\0\0"]

    def test_score_box_at_visible_edge(self):
        size, black = self.score_column(4)
        self.assertEqual(size, (640, 448))
        # draw_rectangle(…,8,view_wview,32): 8…32 пікселі світу від видимого верху × 320/399 (та сама частка екрана, що в оригіналі) × 2:
        # рядки 12.8…51.3
        self.assertTrue(set(range(14, 51)) <= set(black), black[:80])
        self.assertTrue(any(y not in black for y in range(0, 12)))
        self.assertTrue(any(y not in black for y in range(54, 80)))

    def test_score_box_in_240p_is_as_far_from_the_tv_edge(self):
        """D-78 (автор, 2026-12-22): у 480i плашка — з рядка 16 + 12.8 = 28.8 із 480; у 240p видно світ з 7-го пікселя, край — 16-й:
        16 + 6.4 − 7 = 15.4 із 240, тобто 30.8 із 480. Низ — 16 + 25.7 − 7 = 34.7."""
        size, black = self.score_column(3)
        self.assertEqual(size, (640, 240))
        self.assertTrue(set(range(17, 34)) <= set(black), black[:60])
        self.assertTrue(any(y not in black for y in range(7, 15)), black[:60])
        self.assertTrue(any(y not in black for y in range(37, 53)), black[:60])

    def test_mask_menu_not_cropped(self):
        """Ціле 2×: обрана маска (Річард) і «Unavailable» — цілі на екрані, відступ зліва — як у view."""
        with tempfile.TemporaryDirectory() as d:
            p, q = os.path.join(d, "a.ppm"), os.path.join(d, "b.ppm")
            subprocess.run([GSSIM, "466", "--quiet", "--layout", "ps", "--mode", "4", "--press", "LY=-32767@400-404", "--goto",
                            "340:rmTrainstationEntrance", "--shot", "395:" + p, "--shot", "465:" + q], cwd=ROOT, check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            px = []
            for x in (p, q):
                with open(x, "rb") as f:
                    px.append(f.read().split(b"\n", 3)[3])
            a, b = px

        def xs(px, rows, ok):
            return [x for y in rows for x in range(640) if ok(*px[3 * (y * 640 + x):3 * (y * 640 + x) + 3])]
        red = xs(a, range(310, 420), lambda r, g, c: r > 180 and g < 90 and c < 90)
        # sprMasksBig 0: найлівіший червоний — стовпчик 28, origin 55, масштаб 1.5 навколо x = 80 → 39.5 пікселя світу = 79;
        # гойдання ±5° (scrDrawMaskMenu: lengthdir_x(5, …)) на плечі 60·1.5 — ще до ±8 пікселів світу. Обрізана — 0
        self.assertTrue(abs(min(red) - 79) <= 16, min(red))
        # напис: y = view_hview/2 + 12 = 140, видно від 16 → рядок (140 − 16)·2 = 248
        text = xs(b, range(242, 254), lambda r, g, c: g > 110 and c > 110)   # колір — від c_aqua до c_white, праворуч темно
        self.assertTrue(600 <= max(text) < 636, max(text))       # останнє «e» — за 4 пікселі світу до краю


if __name__ == "__main__":
    unittest.main()
