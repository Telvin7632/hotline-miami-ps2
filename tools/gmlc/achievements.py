"""Досягнення всередині гри (R6.z, D-97): накладка на обгортки Steam і таблиця для src/gm/achieve.c.

В exe й порті досягнення веде платформа (Steam, PSN): гра лише кличе SteamSetAchievement(назва) і SteamIncStat(лічильник, n). Тут ці
обгортки кличуть вбудовані hm_achieve / hm_ach_stat; рахує, показує і зберігає achieve.c. Назви й описи — з локалізації порту в копії
користувача (wad_strings_en.json, опис — рядок одразу після назви); у git — лише номери рядків. Пороги лічильників — реверс
HotlineGL.exe (0x8b89e0), «усі інші» для першого — 0x8b7a00 (docs/UPDATED_PORT.md, «Повне порівняння»).
Порядок у списку — Trophies.ini порту. Порядок рядків — формат trophies.dat: нові — лише в кінець.
"""

import json
import os

from gmlc.updated import _apply_events, _apply_scripts, _swap

ALL = "ACH_TROPHY_WHORE"   # відкривається, коли є всі інші
TABLE = (   # назва в коді гри, рядок назви в локалізації, лічильник, поріг
    (ALL, 1755, None, 0), ("ACH_COMBO_BEGINNER", 1761, None, 0), ("ACH_COMBO_INTERMEDIATE", 1759, None, 0), ("ACH_COMBO_PRO", 1771, None, 0),
    ("ACH_COMBO_MASTER", 1781, None, 0), ("ACH_COMBO_KING", 1801, None, 0), ("ACH_PLAYING_POOL", 1757, None, 0),
    ("ACH_NIGEL_LOWRIE", 1763, None, 0), ("ACH_DOMINO_EFFECT", 1765, None, 0), ("ACH_ACED_IT", 1767, None, 0), ("ACH_THE_END", 1773, None, 0),
    ("ACH_KARMA", 1783, "Deaths", 1000), ("ACH_I_GOT_NEW_FRIENDS", 1785, None, 0), ("ACH_KNIFE_FOR_PROS", 1787, None, 0),
    ("ACH_SEWER_ALLIGATOR", 1789, None, 0), ("ACH_EYE_FOR_DETAILS", 1791, None, 0), ("ACH_THE_BOSS", 1793, None, 0),
    ("ACH_1989", 1775, "Kills", 1989), ("ACH_LET_IN_SOME_FRESH_AIR", 1779, "Windows", 200), ("ACH_DOGLOVER", 1769, "Dogs", 99),
    ("ACH_60_TO_CAR", 1833, "Car", 60), ("ACH_THESE_ARE_MY_GUNS", 1797, None, 0), ("ACH_PITCHER", 1803, None, 0),
    ("ACH_ZOO_KEEPER", 1805, None, 0), ("ACH_GUNS_FOR_SHOW", 1799, None, 0), ("ACH_TWO_BIRDS_WITH_ONE_STONE", 1807, None, 0),
    ("ACH_CAT_FIGHT", 1809, None, 0), ("ACH_SMELL_SOMETHING_BURNING", 1811, None, 0), ("ACH_GET_A_LIFE", 1823, None, 0),
    ("ACH_ALWAYS_ON_TOP", 1825, None, 0), ("ACH_SOUNDS_OF_ANIMALS_FIGHTING", 1827, None, 0), ("ACH_BATMAN", 1829, None, 0),
    ("ACH_PLAIN_LUCK", 1831, None, 0), ("ACH_THATS_IT", 1777, None, 0), ("ACH_THAT_IS_IT", 1795, None, 0),
)
# 0 — розкладка exe або запис вводу до версії 15 (не global.hm_updated: нова перша згадка глобальної зсуває нумерацію). Самого hm_ach_item()
# мало: це «список в OPTIONS», з версії 16 і в живій грі він 0 — там hm_ach_main()
ON = "(hm_ach_item() or hm_ach_main())"

SCRIPTS = {
    "SteamSetAchievement": lambda s, w: "hm_achieve(argument0)\n" + s,
    "SteamIncStat": lambda s, w: "hm_ach_stat(argument0,argument1)\n" + s,
    # порт: Джонс зараховується, коли маску взято (scrXboxPlayerHousePickup — image_index 22), або вона вже є (objCrocodileMan Create)
    "scrXboxPlayerHousePickup": lambda s, w: _swap(s, [(
        "global.masks[image_index]=1\n", f'global.masks[image_index]=1\nif {ON} and image_index=22 SteamSetAchievement("ACH_SEWER_ALLIGATOR")\n', 1)], w),
    # «GET A+ ON ALL THE CHAPTERS»: exe дозволяє чотири розділи нижче A+ (розділи без оцінки — 12, 15, 18, 19, але 12, 15 і 19 теж мають 15, тож
    # три оцінені могли бути гіршими); порт (0x819070) пропускає саме ці чотири й вимагає A+ в усіх решти
    "scrCheckGrades": lambda s, w: _swap(s, [(
        "if test<=4 ", f"if {ON} {{\ntest=0\ni=0\nrepeat (20) {{\nif i!=12 and i!=15 and i!=18 and i!=19 and global.grade[i]<15 test=5\ni+=1\n}}\n}}\n"
        "if test<=4 ", 1)], w),
}
# порт на вході в меню перевіряє все, що видно зі збереження (0x5a6570: 0x819560, 0x8196b0, 0x819800, 0x819950, 0x819aa0, 0x819c90): тож
# пройдене до появи досягнень зараховується
_RECHECK = ("scrCheckLetters", "scrCheckUsedKills", "scrCheckUsedThrows", "scrCheckUsedMelee", "scrCheckUsedMasks", "scrCheckUsedGuns",
            "scrCheckMasks", "scrCheckGuns")
# Фінали. exe дає досягнення лише разом із новою маскою (18, 20), порт (0x6e4000) — щоразу. Ці маски дає тільки objBikeEnding (решта — 0…17,
# 19, 21…25), тож маска в збереженні — вже пройдений фінал: його, як і перевірки порту вище, зараховує вхід у меню (D-97).
# Порт ще й обнуляє global.lastgrade без нової маски — не перенесено: його читає лише rmUnlock, куди без нових масок гра не йде.
_ENDINGS = ((0, 18, "ACH_THATS_IT"), (1, 20, "ACH_THAT_IS_IT"))
EVENTS = {
    ("objBikeEnding", "Create"): lambda s, w: _swap(s, [(
        f"if global.ending={e} and global.masks[{m}]=0 {{",
        f'if {ON} and global.ending={e} SteamSetAchievement("{a}")\nif global.ending={e} and global.masks[{m}]=0 {{', 1) for e, m, a in _ENDINGS], w),
    ("objCrocodileMan", "Create"): lambda s, w: _swap(s, [(
        'SteamSetAchievement("ACH_SEWER_ALLIGATOR")', f'if !{ON} or global.masks[22]=1 SteamSetAchievement("ACH_SEWER_ALLIGATOR")', 1)], w),
    ("objTitle", "Create"): lambda s, w: s.rstrip() + "\n" + "\n".join(f"{n}()" for n in _RECHECK)
    + '\nif global.puzzledone=1 SteamSetAchievement("ACH_THE_BOSS")\n'
    + "".join(f'if global.masks[{m}]=1 SteamSetAchievement("{a}")\n' for _, m, a in _ENDINGS),
}


def apply(script_src: dict, objects: list) -> None:
    _apply_scripts(script_src, SCRIPTS)
    _apply_events(objects, EVENTS)


def table(extracted: str) -> list:
    """[(назва в коді, назва, опис, лічильник або "", поріг)]; немає рядків порту — назва в коді й порожній опис."""
    p = os.path.join(extracted, "wad_strings_en.json")
    text = {}
    if os.path.exists(p):
        with open(p, encoding="utf-8") as f:
            text = json.load(f)
    return [(n, text.get(str(k), n[4:].replace("_", " ")), text.get(str(k + 1), ""), st or "", lim) for n, k, st, lim in TABLE]


def write(extracted: str, path: str) -> int:
    def c(s):
        return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'
    rows = table(extracted)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("/* АВТОГЕН tools/gmlc/achievements.py — не редагувати */\n")
        f.write("".join(f"{{ {c(n)}, {c(t.upper())}, {c(d.upper())}, {c(st)}, {lim} }},\n" for n, t, d, st, lim in rows))
    return len(rows)
