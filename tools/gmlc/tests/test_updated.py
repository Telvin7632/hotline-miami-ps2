"""Накладка режиму Updated (tools/gmlc/updated.py, D-73): скрипт ○ «покласти зброю» з scrPlayerPickUp копії.

Перевіряє опорні рядки на справжніх даних гри (build/extracted) і числа, відновлені реверсом HotlineGL.exe.
    python3 -I -m unittest discover -s tools/gmlc/tests -v
"""

import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from gmlc import updated  # noqa: E402
from gmlc.parser import parse  # noqa: E402

EX = os.path.join(ROOT, "build", "extracted", "scripts")


def _read(name):
    with open(os.path.join(EX, name + ".gml"), encoding="utf-8") as f:
        return f.read()


@unittest.skipUnless(os.path.isdir(EX), "build/extracted відсутній")
class TestUpdatedOverlay(unittest.TestCase):
    def setUp(self):
        self.src = {n: _read(n) for n in ("scrPlayerPickUp", "scrXboxPlayerMouse", "scrInitXboxButtons", "scrXboxPlayerShoot",
                                          updated.MOVE_SCRIPT)}

    def test_drop_script(self):
        new = updated.apply(self.src)
        self.assertEqual(new, [updated.DROP_SCRIPT])
        d = self.src[updated.DROP_SCRIPT]
        parse(d)   # розбирається
        lines = [x.strip() for x in d.split("\n") if x.strip()]
        # друга частина scrPlayerPickUp: без жетонів / масок на початку і без кидка в кінці
        self.assertEqual(lines[0], "release=0")
        self.assertNotIn("global.exposed=1", lines)
        self.assertFalse(any(x.startswith("if noweapon=1 global.test=4") for x in lines))
        self.assertFalse(any("noweapon=1 else noweapon=0" in x for x in lines))
        self.assertFalse(any("objToken" in x for x in lines))
        # скидання стоїть перед global.test=0, а цикл with objWeapon лишається
        i_drop = next(i for i, x in enumerate(lines) if x.startswith("if sprite_index=sprPWalkUnarmed nothing=1"))
        self.assertLess(i_drop, lines.index("global.test=0"))
        self.assertIn("with objWeapon {", lines)
        # числа реверсу: ліворуч dir+90 на 8, напрямок dir+70+random(40), швидкість 1+random(2)
        self.assertIn("lengthdir_x(8,dir+90)", d)
        self.assertIn("my_id.direction=dir+70+random(40)", d)
        self.assertIn("my_id.speed=1+random(2)", d)

    def test_handler_and_init(self):
        updated.apply(self.src)
        self.assertIn("checkbutton(0,getid(12))", self.src["scrXboxPlayerMouse"])
        self.assertIn("scrUpdatedDrop()", self.src["scrXboxPlayerMouse"])
        self.assertTrue(self.src["scrInitXboxButtons"].rstrip().endswith("pressb=0"))
        for k in self.src:
            parse(self.src[k])

    def test_anchor_mismatch_fails(self):
        self.src["scrPlayerPickUp"] = self.src["scrPlayerPickUp"].replace("global.exposed=1", "global.exposed=2")
        with self.assertRaises(updated.UpdatedError):
            updated.apply(self.src)


@unittest.skipUnless(os.path.isdir(EX), "build/extracted відсутній")
class TestStageClear(unittest.TestCase):
    """«STAGE CLEAR» не чекає на objECrawl (HotlineGL.exe 0x46c6e8…0x46c73c); objPigButcher (0x45a644) — як exe."""

    def test_only_player_steps(self):
        with open(os.path.join(os.path.dirname(EX), "objects.json"), encoding="utf-8") as f:
            objects = json.load(f)

        def code():
            return {(o["name"], e["name"], e["number"], k): a["args"][0].replace("\r\n", "\n") for o in objects for e in o["events"]
                    for k, a in enumerate(e["actions"]) if a["kind"] == 7 and a["args"]}
        a = code()
        updated.apply_clear(objects)
        b = code()
        self.assertEqual({k[:2] for k in a if a[k] != b[k]}, {("objPlayerMouse", "Step"), ("objPlayerBiker", "Step")})
        for k in a:
            self.assertEqual(b[k].replace("hm_crawl_alive(instance_number(objECrawl))", "instance_number(objECrawl)"), a[k])

    def test_port_own_variables_are_declared_globalvar(self):
        self.assertIn("globalvar check;", _read("scrGoGetWeapon"))
        self.assertEqual(updated.OWN_VARS, ("check",))


class TestOverlayAssets(unittest.TestCase):
    """Спрайти накладки (tools/gmlc/overlay_assets.py): гліф шрифту порту з копії гри, точка прив'язки значка."""

    def test_spec(self):
        from gmlc import overlay_assets as oa
        names = [s["name"] for s in oa.SPRITES]
        self.assertEqual(len(names), len(set(names)))
        icon = next(s for s in oa.SPRITES if s["name"] == "sprUpdCrossButton")
        # точка прив'язки — як у спрайта порту (WAD AG/sprCrossButtonPS3: origin (5, 25)); гліф × шрифту fntDate
        self.assertEqual((icon["font"], icon["glyph"], icon["xorig"], icon["yorig"]), ("fntDate", 2, 5, 25))

    @unittest.skipUnless(os.path.isdir(os.path.join(ROOT, "build", "extracted", "wad_glyphs")),
                         "гліфи не витягнуто (extract_all --wad)")
    def test_glyph_from_copy(self):
        from gmlc import overlay_assets as oa
        icon = next(s for s in oa.SPRITES if s["name"] == "sprUpdCrossButton")
        img = oa.image(os.path.join(ROOT, "build", "extracted"), icon)
        self.assertEqual(img.size, (11, 11))   # як значок над стрілкою на відео


@unittest.skipUnless(os.path.exists(os.path.join(ROOT, "build", "extracted", "wad_strings_en.json")),
                     "локалізацію порту не витягнуто (extract_all --wad)")
class TestUpdatedText(unittest.TestCase):
    """Тексти Updated (tools/gmlc/updated_text.py) на даних копії: структурне зіставлення і гліфи PS."""

    def test_build(self):
        from gmlc import updated_text as ut
        m = ut.build(os.path.join(ROOT, "build", "extracted"))
        glyphs = {ord(c) for v in m.values() for c in v if ord(c) < 32}
        self.assertTrue(glyphs <= set(ut.GLYPHS_USED), glyphs)
        self.assertEqual(glyphs, set(ut.GLYPHS_USED))          # усі значки зі скріншотів PS-версії використано
        self.assertFalse(any("%" in v for v in m.values()))   # плейсхолдери порту розгорнуто
        self.assertTrue(any(k.startswith("[") for k in m))    # пари геймпад / клавіатура (підказки, перезапуск)
        self.assertGreaterEqual(sum(1 for k in m if not k.startswith("[")), 16)   # рядки туторіалу

    def test_expand_unknown_fails(self):
        from gmlc import updated_text as ut
        with self.assertRaises(ut.UpdatedTextError):
            ut.expand_ps("%MOVEMENT_KEYS% TO WALK")


class TestCrosshairOverlay(unittest.TestCase):
    """Приціл захоплення цілі (Updated): без bm_add, c_red за instance_exists(global.enemy) — реверс HotlineGL.exe."""

    SRC = "\n".join([
        "a=1",
        "draw_sprite_ext(sprite_index,image_index,px+1,py+1,1,1,0,c_black,0.5)",
        "draw_set_blend_mode(bm_add)",
        "draw_sprite_ext(sprite_index,image_index,px,py,1,1,0,c_white,1)",
        "draw_set_blend_mode(bm_normal)",
        "b=2",
    ])

    def test_rule(self):
        out = updated.make_crosshair_draw(self.SRC)
        parse(out)
        lines = [x.strip() for x in out.split("\n")]
        i = lines.index("if global.hm_updated {")
        self.assertEqual(lines[i + 1], "if instance_exists(global.enemy) "
                         "draw_sprite_ext(sprite_index,image_index,px,py,1,1,0,c_red,1) "
                         "else draw_sprite_ext(sprite_index,image_index,px,py,1,1,0,c_white,1)")
        # гілка exe — без змін: bm_add і білий приціл; bm_normal після блоку лишається
        self.assertEqual(lines[i + 2:i + 6], ["} else {", "draw_set_blend_mode(bm_add)",
                                             "draw_sprite_ext(sprite_index,image_index,px,py,1,1,0,c_white,1)", "}"])
        self.assertEqual(lines[i + 6], "draw_set_blend_mode(bm_normal)")
        self.assertEqual(lines[0], "a=1")
        self.assertEqual(lines[-1], "b=2")

    def test_anchor_mismatch_fails(self):
        for bad in (self.SRC.replace("c_black,0.5", "c_black,1"), self.SRC.replace(",c_white,1)", ",c_red,1)"),
                    self.SRC.replace("bm_normal", "bm_subtract"), self.SRC + "\ndraw_set_blend_mode(bm_add)"):
            with self.assertRaises(updated.UpdatedError):
                updated.make_crosshair_draw(bad)

    @unittest.skipUnless(os.path.exists(os.path.join(ROOT, "build", "extracted", "objects.json")), "build/extracted відсутній")
    def test_effectors_from_copy(self):
        import json
        with open(os.path.join(ROOT, "build", "extracted", "objects.json"), encoding="utf-8") as f:
            objects = json.load(f)
        updated.apply_objects(objects)
        n = 0
        for o in objects:
            if o.get("name") in updated.CROSSHAIR_OBJECTS:
                for e in o["events"]:
                    if e["type"] == "Draw":
                        code = next(a for a in e["actions"] if a["kind"] == 7)["args"][0]
                        parse(code)
                        self.assertEqual(code.count("if global.hm_updated {"), 1)
                        self.assertIn(",c_red,1)", code)
                        n += 1
        self.assertEqual(n, len(updated.CROSSHAIR_OBJECTS))


@unittest.skipUnless(os.path.isfile(os.path.join(EX, updated.MOVE_SCRIPT + ".gml")), "build/extracted відсутній")
class TestUpdatedMove(unittest.TestCase):
    """Рух від нахилу стіка (реверс HotlineGL.exe, docs/UPDATED_PORT.md): структура накладки на копії гри."""

    def setUp(self):
        self.src = _read(updated.MOVE_SCRIPT)

    def test_structure(self):
        out = updated.make_move(self.src)
        parse(out)
        lines = [x.strip() for x in out.split("\n")]
        # хрестовина в порядку блоків порту: гілка маски 20 — 4,3,2,1; звичайна — 3,4,1,2
        ids = [int(x.split("getid(")[1].split(")")[0]) for x in lines if x.startswith("if checkbutton(0,getid(")]
        self.assertEqual(ids, [4, 3, 2, 1, 3, 4, 1, 2])
        an = [x for x in lines if x.startswith("if point_distance(0,0,hm_stick_x(0),hm_stick_y(0))>")]
        self.assertEqual(an, ["if point_distance(0,0,hm_stick_x(0),hm_stick_y(0))>12000 {"] * 2)
        self.assertIn("myxspeed=hm_stick_x(0)*(myspeed/-32768)", lines)
        self.assertIn("myyspeed=-hm_stick_y(0)*(myspeed/-32768)", lines)
        self.assertIn("myxspeed=hm_stick_x(0)*(myspeed/32768)", lines)
        self.assertIn("myyspeed=-hm_stick_y(0)*(myspeed/32768)", lines)
        # оригінальні блоки стіка лишаються (гілка exe): 8 блоків + 2 умови гальмування
        self.assertEqual(sum(1 for x in lines if x.startswith("if leftthumb_")), 10)
        dec = [x for x in lines if x.startswith("if leftthumb_") and " and " in x]
        self.assertTrue(dec[0].endswith("and !(hm_analog_move() and (checkbutton(0,getid(3)) or checkbutton(0,getid(4)))) {"))
        self.assertTrue(dec[1].endswith("and !(hm_analog_move() and (checkbutton(0,getid(2)) or checkbutton(0,getid(1)))) {"))
        # без нових згадок global.* (нумерація глобальних і хеші записів .rec)
        self.assertEqual(out.count("global."), self.src.count("global."))

    def test_anchor_mismatch_fails(self):
        with self.assertRaises(updated.UpdatedError):
            updated.make_move(self.src.replace("if global.maskindex=20 {", "if global.maskindex=21 {"))
        lines = self.src.replace("\r\n", "\n").split("\n")
        i = next(k for k, x in enumerate(lines) if x.strip().startswith("if leftthumb_x(0)>15000"))
        lines.insert(i, "x+=1")   # чужий рядок у гілці стіка
        with self.assertRaises(updated.UpdatedError):
            updated.make_move("\n".join(lines))


if __name__ == "__main__":
    unittest.main()
