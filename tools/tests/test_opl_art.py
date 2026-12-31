"""Обкладинка й опис для Open PS2 Loader, PDF для друку (tools/opl_art.py) — без картинок гри й без мережі"""
import io
import os
import re
import shutil
import sys
import tempfile
import unittest

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import make_iso  # noqa: E402
import opl_art  # noqa: E402
from builder import core  # noqa: E402


def picture(w, h, kind="JPEG", mode="RGB"):
    f = io.BytesIO()
    Image.new(mode, (w, h), (200, 30, 90, 255)[:len(mode)]).save(f, kind)
    return f.getvalue()


class TestOplArt(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp)

    def write(self, rel, data):
        p = os.path.join(self.tmp, *rel.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data)
        return p

    def pictures(self):
        return opl_art.pictures(os.path.join(self.tmp, "steam"), raw=os.path.join(self.tmp, "raw"))

    def test_same_game_id_everywhere(self):
        self.assertRegex(core.ISO_NAME, r"^\w{4}_\d{3}\.\d{2}\..+\.iso$")   # OPL: isValidIsoName
        self.assertEqual({core.ISO_NAME[:11], opl_art.GAME}, {make_iso.BOOT})

    def test_files_fit_opl(self):
        steam = {"cover": Image.new("RGB", (600, 900)), "hero": Image.new("RGB", (1920, 620)), "logo": Image.new("RGBA", (640, 360), (9, 9, 9, 255))}
        for name, pics, kinds in (("own", {}, {"COV", "ICO", "BG"}), ("steam", steam, {"COV", "ICO", "BG", "LGO"})):
            root = os.path.join(self.tmp, name)
            opl_art.write_opl(root, pics)
            self.assertEqual(set(os.listdir(os.path.join(root, "ART"))), {f"{opl_art.GAME}_{k}.png" for k in kinds})
            for k in kinds:
                with Image.open(os.path.join(root, "ART", f"{opl_art.GAME}_{k}.png")) as im:
                    self.assertLessEqual(max(im.size), 1024)
                    self.assertLessEqual(im.width * im.height * 4, 720 * 512 * 4)
                    self.assertEqual(im.mode, "RGBA" if k in ("ICO", "LGO") else "P", k)
            with Image.open(os.path.join(root, "ART", opl_art.GAME + "_ICO.png")) as im:   # кругла, з отвором
                self.assertEqual([im.getpixel(p)[3] for p in ((0, 0), (64, 64), (64, 20))], [0, 0, 255])

    def test_settings_of_the_game_in_opl_stay(self):
        p = self.write("CFG/" + opl_art.GAME + ".cfg", b"$Compatibility=3\r\nTitle=Old\r\nPlayers=1\r\n$DMA=7\r\n")
        for _ in range(2):   # удруге — той самий файл
            opl_art.write_opl(self.tmp, {})
            with open(p, "rb") as f:
                lines = f.read().decode().split("\r\n")
            self.assertEqual(lines[len(opl_art.INFO):], ["$Compatibility=3", "Players=1", "$DMA=7", ""])
            self.assertIn("Title=Hotline Miami", lines)
        self.assertTrue(all(re.fullmatch(r"[ -~]+", v) and len(v) < 256 for v in opl_art.INFO.values()))

    def test_pictures_from_the_steam_cache(self):
        self.assertEqual(self.pictures(), {})
        cache = "steam/appcache/librarycache/"
        self.write(cache + "219150/0a1b/library_600x900.jpg", picture(300, 450))   # нові клієнти — у теці з хешем
        self.write(cache + "219150_library_hero.jpg", picture(1920, 620))           # старі — поруч
        self.write(cache + "219150/logo.png", picture(640, 360, "PNG", "RGBA")[:60])   # обірваний файл
        got = self.pictures()
        self.assertEqual({k: v.size for k, v in got.items()}, {"cover": (300, 450), "hero": (1920, 620)})
        shutil.rmtree(os.path.join(self.tmp, "steam"))
        self.assertEqual(set(self.pictures()), {"cover", "hero"})   # удруге — зі своєї копії

    def test_own_pictures_on_the_strip(self):
        self.assertEqual(opl_art.own_logos(self.tmp), {})
        im = Image.new("RGBA", (400, 100))
        im.paste((10, 10, 10, 255), (100, 20, 300, 80))
        im.save(os.path.join(self.tmp, "front.png"))
        self.write("spine.png", b"not a picture")
        got = opl_art.own_logos(self.tmp)
        self.assertEqual({k: v.size for k, v in got.items()}, {"front": (200, 60)})   # без прозорих полів
        self.assertEqual(got["front"].getpixel((100, 30)), (255, 255, 255, 255))      # темне на чорному стало білим
        top = opl_art.front(got, 1400, 2000)
        self.assertEqual(top.getpixel((round(2000 * opl_art.PLATE * 0.7), round(2000 * opl_art.PLATE / 2))), (255, 255, 255))

    def test_pdf_has_two_a4_pages(self):
        with open(opl_art.write_pdf(os.path.join(self.tmp, "x", "cover.pdf"), {}), "rb") as f:
            data = f.read()
        boxes = [[float(x) for x in m.split()] for m in re.findall(rb"/MediaBox\s*\[([^\]]+)\]", data)]
        self.assertEqual(len(boxes), 2)
        for b in boxes:   # 297 × 210 мм у пунктах
            self.assertAlmostEqual(b[2], 297 / 25.4 * 72, delta=0.5)
            self.assertAlmostEqual(b[3], 210 / 25.4 * 72, delta=0.5)


if __name__ == "__main__":
    unittest.main()
