"""Чим і де гра малює тексти: спільне для редактора (build_editor.py), перевірки ширини (check.py) і набору знаків японських шрифтів
(gmlc/pack_lang.py: ja_chars). Ролі дає extract.py."""
import re

# роль → шрифт і видима ширина (режим «2×»: 320 пікселів світу; числа — hud-функції draw.c, lang.c і achieve.c); group — розділ у списку.
# condition ширше за екран гра зменшує (hm_fit_scale) — 460 ще читається;
# two — довший напис гра сама ділить на два рядки (gm_two_rows; 2 — і після дефіса), max — на рядок, one — до якої ширини лишається один
TALK = {"font": "fntScore", "talk": 1}
MENU = {"font": "fntMenu", "max": 304}
ROLES = {
    "": {"font": "fntDate", "max": 304},
    "line1": TALK, "line2": TALK,
    "question1": {"font": "fntScore", "max": 312}, "question2": {"font": "fntScore", "max": 312},
    "alt": dict(MENU, group="Меню"), "choice": dict(MENU, group="Меню"), "chapter": dict(MENU, group="Глави й рівні", two=1), "pretitle": dict(MENU, group="Глави й рівні", max=383),
    "title": {"font": "fntChapter", "max": 304, "one": 370, "two": 1, "group": "Глави й рівні"}, "parttitle": {"font": "fntPart", "max": 304, "group": "Глави й рівні"},
    "leveltitle": {"font": "fntDate", "max": 304, "group": "Глави й рівні"}, "hint": {"font": "fntDate", "max": 304, "two": 1, "group": "Підказки на завантаженні"},
    "name": dict(MENU, group="Маски", max=190), "description": {"font": "fntDescription", "max": 166, "group": "Маски"}, "gun": {"font": "fntPointShow", "max": 262, "two": 2, "group": "Зброя"},
    "move": dict(MENU, group="Керування"), "condition": dict(MENU, group="Керування", max=460),
    "ammostring": {"font": "fntScore", "max": 300, "group": "Напис у бою"}, "scorestring": {"font": "fntScore", "max": 300, "group": "Напис у бою"},
    "finishstring": {"font": "fntScore", "max": 300, "group": "Напис у бою"}, "ds_list_add": {"font": "fntFeats", "max": 300, "group": "Рахунок"},
    "type": {"font": "fntDetails", "max": 120, "group": "Рахунок"}, "parscore": {"font": "fntPointShow", "max": 200, "group": "Рахунок"},
    "topic": {"font": "fntTopic", "max": 304, "group": "Титри"}, "credits": {"font": "fntDate", "max": 304, "group": "Титри"}, "creditlist": {"font": "fntCreditList", "max": 304, "group": "Титри"},
    "рушій": {"font": "fntWarning", "max": 304, "group": "Карта пам'яті"}, "locked": dict(MENU, group="Глави й рівні", max=264), "stat": {"font": "fntPointShow", "max": 210, "group": "Рахунок"}, "досягнення": {"font": "fntWarning", "max": 304, "two": 1, "group": "Досягнення"},
}

# порт лишає їх англійськими й малює шрифтом самої гри (hud_anchor.py: BASE_FONTS), а не шрифтом мови; українська їх перекладає
BASE = {"chapter", "pretitle", "title", "name", "locked", "parscore", "credits"}

# гра цього не показує: списки бонусів ніхто не кличе, а «NEW WEAPON» починається з gun[7]
UNUSED = re.compile(r"scr(Compile|Create)BonusList:|objWeaponUnlock Create:(2[5-9]|3[01])$")


def fix(r):
    """ширина залежить не лише від ролі"""
    if r["role"] == "type" and r["where"].startswith("objScoreStats"):
        r["role"] = "stat"   # рядки рахунку — великим шрифтом, до цифр (330 − 4 · 15 − 60)
    if r["role"] == "title" and r["text"] == "LOCKED":
        r["role"] = "locked"   # лише у виборі глави, а там назви — шрифтом меню з шарами до 1.21
    if all(UNUSED.match(w) for w, *_ in r.get("at") or [(r["where"],)]):   # «PRESSURE PICKUP» є і в невживаному списку, і в справжньому
        r["unused"] = 1
