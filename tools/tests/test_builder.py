"""Збирач для Windows (R9.1): рецепт із Makefile.ps2, пошук гри, копіювання, помилки. Сам .exe тут не перевіряється (tools/builder/make_dist.sh)."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import unittest.mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from builder import app, core, guides, recipe  # noqa: E402

TC = os.environ.get("PS2DEV", "/usr/local/ps2dev")


class TestRecipe(unittest.TestCase):
    def test_unknown_command_is_an_error(self):
        with self.assertRaises(SystemExit):
            recipe.commands("mkdir -p x\ncurl http://x\n", TC)

    @unittest.skipUnless(os.path.isdir(TC) and shutil.which("make") and os.path.isfile(os.path.join(ROOT, "build/game/objects_0.c")), "немає PS2SDK або build/game")
    def test_whole_makefile(self):
        r = recipe.generate()
        self.assertEqual([a[0] for a in r["link"]], ["python3", "mips64r5900el-ps2-elf-gcc", "python3"])
        objs = {c[0][c[0].index("-o") + 1] for c in r["compile"]}
        linked = {x for x in r["link"][1] if x.endswith(".o")}
        self.assertEqual(objs, linked)   # кожен об'єкт компонування має свою команду, і зайвих немає
        text = repr(r)
        self.assertNotIn(TC, text)       # усі шляхи до тулчейна замінено
        self.assertNotIn(ROOT, text)
        self.assertTrue({os.path.dirname(o) for o in objs} <= set(r["dirs"]))


class TestArchive(unittest.TestCase):
    def test_every_script_the_builder_runs_is_in_the_archive(self):
        def read(rel):
            with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
                return f.read()
        listed = re.search(r"git ls-files (.*?)\|", read("tools/builder/make_dist.sh"), re.S)[1].replace("\\\n", " ").split()
        ran = set(re.findall(r'script\("(tools/[\w/]+\.py)"', read("tools/builder/core.py")))
        self.assertIn("tools/opl_art.py", ran)
        for name in ran | {f"tools/{m}.py" for m in re.findall(r"^import (repo_art)", read("tools/opl_art.py"), re.M)}:
            self.assertTrue(any(name == x or name.startswith(x + "/") for x in listed), name)


class TestGuides(unittest.TestCase):
    def test_plain_text(self):
        self.assertEqual(guides.plain("# A b\n\n- **x**: `y.elf`\n"), "A b\r\n===\r\n\r\n- x: y.elf\r\n")

    def test_same_sections_in_both_languages(self):
        shape = []
        for lang in ("en", "uk"):
            with open(os.path.join(ROOT, "docs", "user", f"GUIDE.{lang}.md"), encoding="utf-8") as f:
                t = f.read()
            shape.append([line.split(" ")[0] for line in t.splitlines() if line.startswith("#")])
            for name in (core.EXE, core.WAD, "HotlinePS2Builder.log", core.ISO_NAME, "HOTLINE_PS2"):
                self.assertIn(name, t, lang)
        self.assertEqual(*shape)


class TestCore(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp)

    def write(self, rel, data=b""):
        p = os.path.join(self.tmp, *rel.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data)
        return p

    def test_steam_libraries(self):
        p = self.write("l.vdf", b'"libraryfolders"\n{\n "0"\n {\n  "path"\t\t"C:\\\\Steam"\n  "apps" { "219150" "1" }\n }\n "1" { "path" "D:\\\\Games lib" }\n}\n')
        self.assertEqual([x.replace("\\", "/") for x in core.libraries(p)], ["C:/Steam", "D:/Games lib"])
        self.assertEqual(core.libraries(p + "x"), [])

    def builder(self):
        os.makedirs(os.path.join(self.tmp, "engine"), exist_ok=True)
        return core.Builder(self.tmp, os.path.join(self.tmp, "game"), log=lambda s: None, jobs=1, python=[sys.executable, "-I"])

    def test_game_checks(self):
        b = self.builder()
        with self.assertRaises(core.BuildError) as e:
            b.check()
        self.assertEqual(e.exception.code, "no_game")
        for n in (core.EXE, core.WAD):
            self.write("game/" + n, b"x")
        with self.assertRaises(core.BuildError) as e:
            b.check()
        self.assertEqual(e.exception.code, "version")

    def test_editions(self):
        """Steam або GOG; exe одного видання з WAD іншого — ні"""
        b = self.builder()
        for n in (core.EXE, core.WAD):
            self.write("game/" + n, b"x")
        with unittest.mock.patch.object(core, "FREE_NEED", 0):
            for exe, wad, want in (("Steam", "Steam", "Steam"), ("GOG", "GOG", "GOG"), ("Steam", "GOG", None), ("GOG", "Steam", None)):
                sums = {core.EXE: core.EDITIONS[exe][core.EXE], core.WAD: core.EDITIONS[wad][core.WAD]}
                with unittest.mock.patch.object(core, "sha256", lambda p, step: sums[os.path.basename(p)]):
                    if want:
                        b.check()
                        self.assertEqual(b.edition, want)
                    else:
                        with self.assertRaises(core.BuildError) as e:
                            b.check()
                        self.assertEqual(e.exception.code, "version")

    def test_game_is_found_in_steam_then_gog(self):
        steam, gog = os.path.join(self.tmp, "Steam"), os.path.join(self.tmp, "GOG Games", "Hotline Miami")
        with unittest.mock.patch.object(core, "steam_dirs", lambda: [steam]), unittest.mock.patch.object(core, "gog_dirs", lambda: [gog]):
            self.assertEqual(core.find_game(), "")
            self.write("GOG Games/Hotline Miami/" + core.EXE)
            self.assertEqual(core.find_game(), gog)
            self.write("Steam/steamapps/common/hotline_miami/" + core.EXE)
            self.assertEqual(core.find_game(), os.path.join(steam, core.GAME_DIR))

    def test_failed_and_cancelled_commands(self):
        b = self.builder()
        with self.assertRaises(core.BuildError) as e:
            b.run([sys.executable, "-c", "print('why'); raise SystemExit(3)"], "compile")
        self.assertIn("why", e.exception.detail)
        b.cancel()
        with self.assertRaises(core.Cancelled):
            b.run([sys.executable, "-c", "pass"], "compile")

    def test_usb_copies_only_what_changed(self):
        b = self.builder()
        b.out = os.path.join(self.tmp, "engine/build/ps2")
        self.write("engine/build/ps2/hm_packed.elf", b"elf")
        for n in ("sfx.bin", "art.bin", "music/A.hms"):
            self.write("engine/build/game/" + n, n.encode())
        dst = os.path.join(self.tmp, "stick", "HM")
        b.usb(dst)
        names = sorted(os.path.relpath(os.path.join(d, f), dst).replace("\\", "/") for d, _, fs in os.walk(dst) for f in fs)
        self.assertEqual(names, ["art.bin", "hm_engine.elf", "music/A.hms", "sfx.bin"])
        song = os.path.join(dst, "music", "A.hms")
        os.utime(song, (1, 1))
        b.usb(dst)
        self.assertEqual(os.path.getmtime(song), 1)   # пісні ті самі — не перезаписано
        self.write("engine/build/game/music/A.hms", b"music/B.hms")   # той самий розмір, інший вміст
        b.usb(dst)
        with open(song, "rb") as f:
            self.assertEqual(f.read(), b"music/B.hms")

    def test_disc_image_with_extras(self):
        b, ran = self.builder(), []
        for f in ("check", "extract", "generate", "audio", "compile"):
            setattr(b, f, lambda: None)
        b.out = os.path.join(self.tmp, "engine/build/ps2")
        b.script = lambda name, *args, **kw: ran.append((name, args))
        root, pdf = os.path.join(self.tmp, "stick"), os.path.join(self.tmp, "c.pdf")
        iso = os.path.join(root, "DVD", core.ISO_NAME)
        self.assertEqual(b.build(opl=root, cover=pdf), [iso, os.path.join(root, "ART"), os.path.join(root, "CFG"), pdf])
        self.assertEqual([n for n, _ in ran], ["tools/make_iso.py", "tools/opl_art.py"])
        self.assertIn(iso, ran[0][1])
        self.assertEqual(ran[1][1][-4:], ("--opl", root, "--print", pdf))
        del ran[:]
        self.assertEqual(b.build(iso=iso), [iso])   # без додаткового — лише образ
        self.assertEqual([n for n, _ in ran], ["tools/make_iso.py"])

        def broken(name, *args, **kw):
            if "opl_art" in name:
                raise core.BuildError("internal", "x")
        b.script = broken
        self.assertEqual(b.build(opl=root), [iso])   # обкладинка не вийшла — образ є, і про це сказано
        self.assertEqual(b.warnings, ["w_art"])
        self.assertIn(app.TEXT["en"]["w_art"], app.summary(app.TEXT["en"], [iso], b.warnings))

    def test_no_icons_is_a_warning(self):
        b, ran = self.builder(), []

        def offline(name, *args, **kw):
            ran.append(name)
            if "steam_icons" in name:
                raise core.BuildError("internal", "URLError")
        b.script = offline
        b.extract()
        self.assertEqual(b.warnings, ["w_icons"])
        self.assertEqual(ran[-1], "tools/gm7dec/extract_all.py")   # збірка йде далі

    def test_every_error_has_a_text(self):
        with open(os.path.join(ROOT, "tools/builder/core.py"), encoding="utf-8") as f:
            src = f.read()
        codes = set(re.findall(r'BuildError\("(\w+)"', src)) | {"compile", "internal", "write"}
        for lang, t in app.TEXT.items():
            self.assertEqual(set(t), set(app.TEXT["en"]), lang)
            self.assertLessEqual({"e_" + c for c in codes} | {n for n, _ in core.PHASES} | {"w_art", "w_icons"}, set(t), lang)
            self.assertIn("x", app.message(t, core.BuildError("no_game", "x")))


if __name__ == "__main__":
    unittest.main()
