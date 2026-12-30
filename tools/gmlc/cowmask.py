"""27-ма маска — Рассел (D-99): логіка GML. Рендер — src/gm/cowmask.c, спрайти — gm7dec/wad.py (export_masks) і overlay_assets.py.

Маска є лише в PlayStation-версіях порту; лежить у rmAlley (objSecretMask, image_index 26 — кімнати порту, D-98). Скільки масок у грі,
відповідає hm_mask_count(): 27 або 26 (розкладка exe, запис вводу до версії 15, збірка без файлів порту) — тоді все, як було.
Реверс HotlineGL.exe: тло 0x5eccc0, кров 0x8525b0 / 0x853a50 / 0x854e20, блювотина 0x655ba0, шум 0x5d7d50 / 0x5dd230 / 0x5eb470,
ім'я 0x811360 (docs/UPDATED_PORT.md, «Маска 26»). Ім'я й опис — рядки локалізації з копії гри. usedmask лишається на 26 масок, як у порту.
"""

import json
import os

from gmlc.updated import _apply_events, _apply_scripts, _swap

NAME_ROW, DESC_ROW = 1884, 1885
COUNT = "hm_mask_count()"
_LAST_MASK = "if select=25 objPlayer.masksprite=sprRatMask\n"
_NEW_MASK = _LAST_MASK + "if select=26 objPlayer.masksprite=hm_cow_mask()\n"
_NOISE = ("draw_set_blend_mode(bm_subtract)\ndraw_sprite_tiled(sprScanlines,0,0,my_y)\n",
          "if hm_cow() hm_cow_noise() else {\ndraw_set_blend_mode(bm_subtract)\ndraw_sprite_tiled(sprScanlines,0,0,my_y)\n}\n", 1)


def _do(*pairs):
    return lambda s, w: _swap(s, list(pairs), w)


def _q(s):
    if '"' in s:
        raise ValueError("рядок локалізації з лапками")
    return '"' + s + '"'


def _gore(s, w):
    return _swap(s, [("if global.maskindex=22 {\n", "if global.maskindex=22 or global.maskindex=26 {\n", 1)], w)


def _tables(name, desc):
    scripts = {
        "scrLoadUnlocked": _do(("repeat (25){\nglobal.masks[i]=0\n", f"repeat ({COUNT}-1){{\nglobal.masks[i]=0\n", 1)),
        "scrSaveUnlocked": _do(("repeat (26) {\ntest+=string(global.masks[i])\n", f"repeat ({COUNT}) {{\ntest+=string(global.masks[i])\n", 1)),
        "scrCheckMasks": _do(("repeat (26) {\n", f"repeat ({COUNT}) {{\n", 1)),
        "scrMaskGetName": _do(('if argument0=25 return "Richter"', f'if argument0=25 return "Richter"\nif argument0=26 return {_q(name)}', 1)),
        "scrXboxMaskMenuStart": _do((_LAST_MASK, _NEW_MASK, 1)),
        "scrSurfaceTiles": _do(("if global.surfaces=1 {\nset_automatic_draw(false)\n", "if global.surfaces=1 {\nhm_cow_bake()\nset_automatic_draw(false)\n", 1)),
        "scrGoreShot": _gore, "scrGoreShotgun": _gore, "scrGoreBash": _gore, "scrGoreCut": _gore,
    }
    pink = ("color1=merge_color(c_black,merge_color(merge_color(c_fuchsia,c_aqua,0.5+lengthdir_x(0.5,dir*3.12)),c_red,"
            "0.125+lengthdir_y(0.125,dir*1.73)),0.75+lengthdir_y(0.25,dir*1.73))\n")
    flash = ("color1=merge_color(c_red,c_black,amount)\ncolor2=merge_color(c_maroon,c_black,amount)\n",
             "color1=merge_color(c_yellow,c_black,amount)\ncolor2=merge_color(c_orange,c_black,amount)\n")
    events = {
        ("objMaskMenu", "Create"): _do(
            ("masks=sprite_get_number(sprite_index)\n", f"masks={COUNT}\n", 1),
            ('name[25]="Richter"\n', f'name[25]="Richter"\nif {COUNT}=27 name[26]={_q(name)}\n', 1),
            ('description[25]="Start with silenced uzi"\n', f'description[25]="Start with silenced uzi"\nif {COUNT}=27 description[26]={_q(desc)}\n', 1),
            ("repeat (26) {\nif global.masks[i]=0", f"repeat ({COUNT}) {{\nif global.masks[i]=0", 1)),
        ("objMaskMenu", "KeyPress:vk_enter"): _do((_LAST_MASK, _NEW_MASK, 1)),
        ("objPVomit", "Create"): _do(("if global.maskindex=25 masksprite=sprUnicornMask\n",
                                      "if global.maskindex=25 masksprite=sprUnicornMask\nif global.maskindex=26 masksprite=hm_cow_mask()\n", 1)),
        ("objBackgroundColor", "Draw"): _do(
            (pink, "if hm_cow() " + pink.replace("merge_color(c_fuchsia,c_aqua,", "merge_color(c_red,c_black,") + "else " + pink, 1),
            (flash[0], "color1=merge_color(c_red,c_black,amount)\nif hm_cow() color2=color1 else color2=merge_color(c_maroon,c_black,amount)\n", 1),
            (flash[1], "if hm_cow() {color1=merge_color(c_red,c_black,amount) color2=c_black} else {\n" + flash[1] + "}\n", 1)),
        ("objEffector", "Draw"): _do(_NOISE), ("objEffectorHouse", "Draw"): _do(_NOISE), ("objEffectorInstant", "Draw"): _do(_NOISE),
    }
    return scripts, events


def apply(script_src: dict, objects: list, extracted: str) -> bool:
    """False — немає рядків порту (extract_all без --wad): масок лишається 26."""
    p = os.path.join(extracted, "wad_strings_en.json")
    if not os.path.exists(p):
        return False
    with open(p, encoding="utf-8") as f:
        text = json.load(f)
    scripts, events = _tables(text[str(NAME_ROW)], text[str(DESC_ROW)])
    _apply_scripts(script_src, scripts)
    _apply_events(objects, events)
    return True
