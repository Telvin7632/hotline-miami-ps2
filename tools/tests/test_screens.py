"""Написи на екранах (tools/loc/screens.py): кожною мовою — жодного обрізаного краєм екрана й жодного знака, якого немає у шрифті (D-105)"""
import os
import sys
import types
import unittest
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
GSSIM = os.path.join(ROOT, "build/pc/hm_gssim")
READY = os.path.exists(GSSIM) and os.path.exists(os.path.join(ROOT, "build/extracted/wad_lang.json")) and not os.environ.get("HM_LANG_PO")
# сцени, де знайдено вади 2026-12-30: вибір глави, нова маска, пауза, назви бонусів, рядок про нову зброю, меню масок, опції
SCENES = ("info", "unlock", "pause2", "bonus0", "bonus2", "next", "mask", "menu", "card3")


@unittest.skipUnless(READY, "немає build/pc/hm_gssim або мов порту")
class ScreensTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from gmlc import pack_lang
        from loc import screens
        cls.s = screens
        cls.langs = [c for c, *_ in pack_lang.LANGS]
        for c in cls.langs:
            screens.FONTS[c] = screens.Fonts(c)

    def bad(self, mode, langs):
        a = types.SimpleNamespace(every=2, mode=mode)
        with ThreadPoolExecutor(4) as ex:
            jobs = {(c, n): ex.submit(self.s.run, c, n, a) for c in langs for n in SCENES}
            for (c, n), j in jobs.items():
                rows, shown, _ = j.result()
                self.assertGreater(shown, 20, (c, n))   # сцена справді показала текст
                for what, frames, px, text in rows:
                    if what not in ("поверх", "інакше"):   # окремі тести нижче
                        yield c, n, what, frames, px, text

    def test_nothing_cut_480i(self):
        self.assertEqual([x for x in self.bad(4, self.langs)], [])

    def test_nothing_cut_240p(self):
        self.assertEqual([x for x in self.bad(3, ("en", "ru", "de", "pt", "ja"))], [])

    def test_names_as_in_english(self):
        """картка кожного рівня: мови порту лишають назву англійською, тож кожна літера — там, де в англійській грі («THE METRO» ділилась на два рядки)"""
        a = types.SimpleNamespace(every=4, mode=4)
        scenes = [n for n in self.s.SCENES if "title" in n]
        self.assertGreater(len(scenes), 20)
        with ThreadPoolExecutor(4) as ex:
            list(ex.map(lambda n: self.s.run("en", n, a), scenes))
            for lang in ("ru", "fr", "ja"):
                got = list(ex.map(lambda n: (n, [r for r in self.s.run(lang, n, a)[0] if r[0] == "інакше"]), scenes))
                self.assertEqual([x for x in got if x[1]], [], lang)

    def test_columns_do_not_touch(self):
        """підсумок рівня: назва, стиль гри й рекорд — в одному рядку; пункти паузи й опис рівня — один під одним"""
        a = types.SimpleNamespace(every=2, mode=4)
        for c, scene, words in (("ja", "bonus2", ("スタイル", "ハイスコア")), ("ru", "info", ("НАЧИНАТЬ", "ДА")), ("de", "info", ("STARTEN", "THE METRO"))):
            rows, _, _ = self.s.run(c, scene, a)
            hit = [r for r in rows if r[0] == "поверх" and all(w in r[3] for w in words)]
            self.assertEqual(hit, [], (c, scene))


if __name__ == "__main__":
    unittest.main()
