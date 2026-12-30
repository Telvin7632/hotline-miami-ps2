"""Накладка «меню як в Updated» (D-89, запит автора 2026-12-20) і пункт «моно» (D-86): objTitle, екран CONTROLS, пороги стіка в меню.

Склад меню — реверс HotlineGL.exe (docs/UPDATED_PORT.md, «Меню»), варіант ПК без Steam:
  головне   START GAME · CONTINUE / CHAPTERS · OPTIONS · EXIT GAME (як в exe; ○ тут нічого не робить, а в exe — вихід);
  OPTIONS   CONTROLS · VOLUME — без «360 GAMEPAD», «ADVANCED» і «BACK»: назад — кнопкою;
            DEVIATION(D-90): на PS2 третій пункт — RESOLUTION 480I / 240P (запит автора), на місці «ADVANCED» (індекс 3);
            DEVIATION(D-96): за ним — MEMORY CARD (індекс 4): вибір карти — рівень меню 5 (card.c);
            DEVIATION(D-101): останній — LANGUAGE (R8), лише якщо в збірці є переклад;
  VOLUME    MUSIC n% — утримуваний стік міняє гучність безперервно; × і ○ зберігають і повертають назад.
            DEVIATION(D-86): другий рядок — SOUND STEREO / MONO (запит автора; у порту його немає);
  CONTROLS  17 дій замість 15 (Aim, Lock), кнопки — значками PlayStation (гліфи шрифту порту), а не назвами кнопок Xbox.
Індекси пунктів — як в exe (CONTROLS — 1, VOLUME — 2): інакше переходи після згасання (Draw) читали б select інакше.

hm_upd_menu() — розкладка PS і не відтворення запису до версії 10; інакше діє меню exe (або з «моно», записи версій 7–9).
hm_vol_items() — рядків у VOLUME: 2 (нове: MUSIC, SOUND), 3 (записи 7–9: MUSIC, SOUND, BACK) або 2 (exe: MUSIC, BACK).
hm_mono() — стан, hm_mono(x) — задати (sound.c); зберігається третім рядком volume.dat.
hm_screen_item() — 1, якщо є пункт RESOLUTION (нове меню і платформа вміє; при відтворенні — рядки C у записі); hm_screen() — 0 (480i) / 1
(240p), hm_screen_next() — інший режим. Зберігається четвертим рядком volume.dat; читає його платформа ще до ввімкнення відео.
hm_lang_item() — 1, якщо є пункт LANGUAGE (lang.c); hm_lang() — номер мови, hm_lang(x) — задати, hm_lang_next(±1) — сусідня, hm_lang_name() — підпис; п'ятий рядок volume.dat (четвертий тоді є завжди).
hm_card_item() — 1, якщо є пункт MEMORY CARD (лише разом із RESOLUTION). Екран карт — level=5, select — рядок; стан і малюнок — card.c:
hm_card_open() — рядок або −1; hm_card_ask() — 1 + рядок, якщо гравця є про що спитати на вході в меню; hm_card_move, hm_card_ok (×) і
hm_card_back (○) → 1 — у головне меню, 3 — збереження замінено іншим (меню — з початку, як після виходу з рівня), 4 — в OPTIONS, 10 + k —
стати на рядок k, 20 + k — питання про збереження в слоті k.
hm_ach_main() — 1, якщо в головному меню є ACHIEVEMENTS (D-97): на місці LEADERBOARDS порту, між CONTINUE і OPTIONS. Його індекс — 4, щоб решта
лишились як в exe; рядок і хід — hm_main_row, hm_main_move. Екран — кімната rmControls з іншим вмістом (hm_ach_screen): тло, пальми й переходи ті
самі, сітка значків і написи — achieve.c. hm_ach_item() — 1 лише для записів вводу версії 15: тоді це був останній пункт OPTIONS (level=6).
"""

from gmlc.updated import _apply_events, _apply_scripts, _swap
from gmlc.updated_text import GLYPH_CIRCLE, GLYPH_CROSS, GLYPH_L1, GLYPH_L2, GLYPH_LSTICK, GLYPH_R1, GLYPH_R2, GLYPH_R3, GLYPH_START

NEW = "hm_upd_menu()"
HAS_SCREEN = "hm_screen_item()"
HAS_CARD = "hm_card_item()"
HAS_ACH = "hm_ach_item()"
HAS_LANG = "hm_lang_item()"
ACH_MAIN, ACH_SCREEN = "hm_ach_main()", "hm_ach_screen()"
_ACH_AT = f"3+{HAS_SCREEN}+{HAS_CARD}"   # останній пункт OPTIONS: на ПК RESOLUTION і MEMORY CARD немає
_LANG_AT = _ACH_AT   # разом вони не бувають: ACHIEVEMENTS в OPTIONS — лише в записах версії 15, LANGUAGE там немає
HAS_MONO = f"({NEW} or hm_vol_items()=3)"
_MONO_FLIP = "hm_mono(1-hm_mono()) scrSaveVol()"
_SCREEN_FLIP = "hm_screen_next() scrSaveVol()"
_SCREEN_TEXT = 'alt[3]="RESOLUTION " if hm_screen() alt[3]+="240P" else alt[3]+="480I"'
_CARD_TEXT = 'alt[4]="MEMORY CARD"'
_LANG_FLIP = "hm_lang(hm_lang_next(1)) scrSaveVol()"
_LANG_TEXT = f'alt[{_LANG_AT}]="LANGUAGE "+hm_lang_name()'
_RELOAD = "sxeasy_stop(1) sxeasy_setVolume(0) bgm_Close() game_restart()"   # як вихід із рівня в меню (objPause)
_CARD_KEY = ("if i=1 {level=0 select=0} if i=3 {" + _RELOAD + "} if i=4 {level=1 select=4} if i>=20 select=0 else if i>=10 select=i-10")
_MONO_TEXT = 'alt[1]="SOUND " if hm_mono() alt[1]+="MONO" else alt[1]+="STEREO"'


def _do(*pairs):
    return lambda s, w: _swap(s, [p if len(p) == 3 else (*p, 1) for p in pairs], w)


# ---- objTitle ----
_up = _do(("if level=0 {\nif select>0 select-=1 else select=3\n}", f"if level=0 {{\nif {ACH_MAIN} select=hm_main_move(select,-1) else if select>0 select-=1 else select=3\n}}"),
          ("if select>0 select-=1 else select=4\n", f"if select>{NEW} select-=1 else select=4-2*{NEW}+{HAS_SCREEN}+{HAS_CARD}+{HAS_ACH}+{HAS_LANG}\n"),
          ("if select>0 select-=1 else select=1\n", "if select>0 select-=1 else select=hm_vol_items()-1\n"))
_down = _do(("if level=0 {\nif select<3 select+=1 else select=0\n}", f"if level=0 {{\nif {ACH_MAIN} select=hm_main_move(select,1) else if select<3 select+=1 else select=0\n}}"),
            ("if select<4 select+=1 else select=0", f"if select<4-2*{NEW}+{HAS_SCREEN}+{HAS_CARD}+{HAS_ACH}+{HAS_LANG} select+=1 else select={NEW}"),
            ("if select<1 select+=1 else select=0", "if select<hm_vol_items()-1 select+=1 else select=0"))
_enter = _do(
    ("if level=0 {\nif select=0 {\n", f"if level=0 {{\nif select=4 and {ACH_MAIN} fade=1\nif select=0 {{\n"),
    ("if select=2 {\nlevel=1\nselect=0\n", f"if select=2 {{\nlevel=1\nselect={NEW}\n"),
    ('alt[1]="BACK"\nexit', f'alt[1]="BACK"\nif {HAS_MONO} {{' + _MONO_TEXT + ' alt[2]="BACK"}\nexit'),
    ("if select=3 {\nlevel=4\nselect=0\n",
     f"if select=3 and {HAS_SCREEN} {{if wait=0 {{wait=3 " + _SCREEN_FLIP + "} exit}\n"
     f"if select=4 and {HAS_CARD} {{if wait=0 {{wait=3 i=hm_card_open() if i>=0 {{level=5 select=i}}}} exit}}\n"
     f"if select={_LANG_AT} and {HAS_LANG} {{if wait=0 {{wait=3 " + _LANG_FLIP + "} exit}\n"
     f"if select={_ACH_AT} and {HAS_ACH} {{if wait=0 {{wait=3 level=6 select=0}} exit}}\n"
     "if select=3 {\nlevel=4\nselect=0\n"),
    # wait — як у решті меню: клавіатура на ПК дає і подію клавіші, і геймпад
    ("if level=2 {\nif select=1 {\nscrSaveVol()\nlevel=1\nselect=0\n",
     f"if level=2 {{\nif select=1 and {HAS_MONO} {{if wait=0 {{wait=3 " + _MONO_FLIP + "} exit}\n"
     f"if select=(hm_vol_items()-1)*(1-{NEW}) {{\nscrSaveVol()\nlevel=1\nselect={NEW}\n"))
_back = _do(
    ('if level=0 {\nfile_delete(working_directory+"\\skip") \n', f'if level=0 and !{NEW} {{\nfile_delete(working_directory+"\\skip") \n'),
    ("if level=2 or level=3 {\n", f"if level=2 or level=3 {{\nif {NEW} and level=2 scrSaveVol()\n"),
    ("select=0\nlevel=1\n}", f"select={NEW}\nlevel=1\n}}", 2))


def _side(op):   # scrXboxMenuLeft / Right: wait вже перевірено й задано на початку скрипта
    line = f"if select=0 {{if global.mvol{'>0' if op == '-' else '<1'} global.mvol{op}=0.01 sxeasy_setVolume(1)}}"
    flip = _do((line, line + f"\nif select=1 and {HAS_MONO} {{" + _MONO_FLIP + "}"))
    page = f"if level=6 select=hm_ach_move(select,{op}4)\n"   # список досягнень — на сторінку
    return lambda s, w: flip(s, w).rstrip() + f"\nif level=1 and select=3 and {HAS_SCREEN} {{" + _SCREEN_FLIP + "}" + f"\nif level=1 and select={_LANG_AT} and {HAS_LANG} {{" + _LANG_FLIP.replace("(1)", f"({op}1)") + "}\n" + page


def _key(s, w):   # натиснута клавіша (а не утримувана, як для гучності)
    return s.rstrip() + f"\nif level=2 and select=1 and {HAS_MONO} {{\nif fade=1 or wait>0 exit\nwait=3\n" + _MONO_FLIP + "\n}\n"


def _stick(axis, old, new):   # поріг меню порту — 22500 (глобальна 0x262)
    return [(f"if leftthumb_{axis}(0){op}{old} {{", f"if leftthumb_{axis}(0){op}{sg}({old}+{new - old}*{NEW}) {{") for op, sg in ((">", ""), ("<-", ""))]


MENU_THRESHOLD = 22500
_title_step = _do(
    *_stick("x", 10000, MENU_THRESHOLD), *_stick("y", 10000, MENU_THRESHOLD),
    # у порту ліво / право викликаються щокадру (темп — wait=2), в exe — раз на нахил; «моно» — лише раз на нахил
    *((f"scrXboxMenu{d}()\n}}\n", f"scrXboxMenu{d}()\n}} else if {NEW} and level=2 and select=0 scrXboxMenu{d}()\n") for d in ("Left", "Right")),
    ('if level=2 {\nalt[0]="MUSIC "+string(round(global.mvol*100))+"%"\nrepeat (2) {',
     f'if level=2 {{\nalt[0]="MUSIC "+string(round(global.mvol*100))+"%"\nif {HAS_MONO} {{' + _MONO_TEXT + "}\nrepeat (hm_vol_items()) {"),
    ("if level=1 {\nrepeat (5) {", f"if level=1 {{\nif {NEW} {{i=1 y-=20}}\nif {HAS_SCREEN} {{{_SCREEN_TEXT}}}\nif {HAS_CARD} {{{_CARD_TEXT}}}\nif {HAS_ACH} alt[{_ACH_AT}]=\"ACHIEVEMENTS\"\nif {HAS_LANG} {{{_LANG_TEXT}}}\nrepeat (5-3*{NEW}+{HAS_SCREEN}+{HAS_CARD}+{HAS_ACH}+{HAS_LANG}) {{"),
    ("if level=0 {\nrepeat (4) {", f"if level=1 and {NEW} y+=20\nif level=5 hm_card_draw(x,y,select,dir)\nif level=6 hm_ach_draw(x,y,select)\nif level=0 {{\nif {ACH_MAIN} alt[4]=\"ACHIEVEMENTS\"\nrepeat (4+{ACH_MAIN}) {{"))


def _main_rows(s, w):   # у блоці головного меню рядок пункту i — hm_main_row(i)
    a = s.index(f"repeat (4+{ACH_MAIN}) {{")
    b = s.index("\nif level=4 {", a)
    return s[:a] + _swap(s[a:b], [("i*20", "hm_main_row(i)*20", 3)], w) + s[b:]



def _card(call):   # × / ○ на екрані карт; решта скрипта — для інших рівнів меню
    return lambda s, w: f"if level=5 {{\nif wait=0 {{wait=3 i={call} {_CARD_KEY}}}\nexit\n}}\n" + s


def _then(f, g):
    return lambda s, w: g(f(s, w), w)


def _tail(line):
    return lambda s, w: s.rstrip() + "\n" + line + "\n"


_up, _down = (_then(f, _tail(f"if level=5 select=hm_card_move(select,{d})")) for f, d in ((_up, -1), (_down, 1)))
_up, _down = (_then(f, _tail(f"if level=6 select=hm_ach_move(select,{d})")) for f, d in ((_up, -1), (_down, 1)))
_ach_close = lambda s, w: f"if level=6 {{\nif wait=0 {{wait=3 level=1 select={_ACH_AT}}}\nexit\n}}\n" + s   # × і ○ — назад в OPTIONS
_enter, _back = (_then(_then(f, _card(c)), _ach_close) for f, c in ((_enter, "hm_card_ok(select)"), (_back, "hm_card_back()")))

# ---- CONTROLS (scrInitControls порту — 0x81d060): дія, кнопка, умова, спрайт; порядок — порту ----
_X, _O, _L1, _L2, _R1 = (chr(g) for g in (GLYPH_CROSS, GLYPH_CIRCLE, GLYPH_L1, GLYPH_L2, GLYPH_R1))
CONTROLS = (
    ("Walk", chr(GLYPH_LSTICK), "", "sprPWalkUnarmed"),
    ("Aim", chr(GLYPH_R3), "", "sprPWalkM16"),
    ("Lock", chr(GLYPH_R3) + "/" + chr(GLYPH_R2), "", "sprEWalkUnarmed"),
    ("Interact", _X, "(story object)", "sprPWalkUnarmed"),
    ("Punch", _R1, "(unarmed)", "sprPAttackPunch"),
    ("Pick Up", _L1, "(close to weapon)", "sprPWalkUnarmed"),
    ("Swing Weapon", _R1, "(melee weapon)", "sprPAttackBat"),
    ("Shoot Weapon", _R1, "(firearm)", "sprPAttackShotgun"),
    ("Throw Weapon", _L1, "(when armed)", "sprPWalkKnife"),
    ("Drop Weapon", _O, "(when armed)", "sprPWalkBat"),
    ("Finish Enemy", _X, "(close to enemy)", "sprPAttackBash"),
    ("Look", _L2, "", "sprPWalkUnarmed"),
    ("Human Shield", _X, "(close to fallen enemy)", "sprPHumanShieldDoubleBarrel"),
    ("Advance Dialogue", _X, "(cutscene)", "sprPWalkUnarmed"),
    ("Skip Dialogue", _X, "(Hold during cutscene)", "sprPWalkUnarmed"),
    ("Pause Menu", chr(GLYPH_START), "", "sprPWalkUnarmed"),
    ("Restart", _X, "", "sprPWalkUnarmed"),
)


def _init_controls(s, w):
    rows = "\n".join(f'move[{k}]="{m}" control[{k}]="{c}" condition[{k}]="{q}" sprite[{k}]={spr}' for k, (m, c, q, spr) in enumerate(CONTROLS))
    return s.rstrip() + f"\nif {NEW} {{\n{rows}\n}}\n"


_LAST = len(CONTROLS) - 1 - 14
# приціл біля гравця (0x610230): Lock — червоний на ворогові, Aim — білий за 40 пікселів уперед; кадр +0.4 за кадр гри = (dir − 90) · 1.6
_CURSOR = f"""if {NEW} {{
if move[select]="Lock" {{
draw_sprite_ext(sprCursor,(dir-90)*1.6,room_width/2+1,room_height/2+1,1,1,0,c_black,0.5)
draw_sprite_ext(sprCursor,(dir-90)*1.6,room_width/2,room_height/2,1,1,0,c_red,1)
}}
if move[select]="Aim" {{
draw_sprite_ext(sprCursor,(dir-90)*1.6,room_width/2+1+lengthdir_x(40,mapdir),room_height/2+1+lengthdir_y(40,mapdir),1,1,0,c_black,0.5)
draw_sprite_ext(sprCursor,(dir-90)*1.6,room_width/2+lengthdir_x(40,mapdir),room_height/2+lengthdir_y(40,mapdir),1,1,0,c_white,1)
}}
}}
"""
# екран досягнень: свій крок замість CONTROLS; назва — ті самі шари, що в CONTINUE й CONTROLS (невідкрите — сіре)
_ACH_STEP = f"""if {ACH_SCREEN} {{
if global.xbox=1 {{
if checkbutton(0,getid(6)) {{
if pressback=0 {{
pressback=1
scrXboxControlsBack()
}}
}} else pressback=0
if fade=0 select=hm_ach_nav(select,leftthumb_x(0),leftthumb_y(0))
}}
if !surface_exists(global.surf1) exit
surface_set_target(global.surf1)
draw_clear_alpha(c_black,0)
draw_set_halign(fa_center)
draw_set_valign(fa_center)
texts=7+lengthdir_x(15,dir*15)
if texts<1 texts=1
if texts>22 texts=22
i=0
repeat (texts) {{
if hm_ach_got(select) draw_set_color(merge_color(merge_color(c_lime,c_yellow,0.5+lengthdir_x(0.5,dir*3.232)),c_white,i*(1/22)))
else draw_set_color(merge_color(c_gray,c_white,i*(1/22)))
hm_ach_title(room_width/2,68-i*0.5,select,i)
i+=1
}}
surface_reset_target()
exit
}}
"""


def _ach_draw(s, w):
    """Тло й переходи CONTROLS — спільні; гравець зі зброєю — ні, вид не хитається (плитки мають лишитися піксель у піксель)."""
    a, b = s.index('if move[select]="Drop Weapon"'), s.index("\ndir+=0.25\n")
    s = s[:a] + f"if {ACH_SCREEN}=0 {{\n" + s[a:b] + "\n}" + s[b:]
    a, b = s.index("global.x=x\nglobal.y=y\n"), s.index("view_angle[0]=lengthdir_y(3,dir*3.33)\n")
    s = s[:a] + f"if {ACH_SCREEN} hm_ach_grid(select,dir) else {{\n" + s[a:b] + "}\n" + s[b:]
    bars = "draw_rectangle(0,room_height,room_width,room_height-44,0)\n"
    return _swap(s, [("view_angle[0]=lengthdir_y(3,dir*3.33)\n", f"view_angle[0]=lengthdir_y(3,dir*3.33)*(1-{ACH_SCREEN})\n", 1),
                     (bars, bars + f"if {ACH_SCREEN} hm_ach_bars(select,c_amount)\n", 1)], w)


_PLAYER = "draw_sprite_ext(sprite_index,image_index,room_width/2,room_height/2,1,image_yscale,mapdir,c_white,1)\n"
_controls_step = _do(
    *_stick("x", 15000, MENU_THRESHOLD),
    ("draw_set_color(merge_color(c_orange,c_white,0.5+lengthdir_x(0.5,dir*16)))\n",   # значки — гліфи fntScore, як у порту
     f"if {NEW} draw_set_font(fntScore)\ndraw_set_color(merge_color(c_orange,c_white,0.5+lengthdir_x(0.5,dir*16)))\n"),
    ("draw_text_transformed(room_width/2,room_height*0.67,control[select],1,1,0)\n",
     "draw_text_transformed(room_width/2,room_height*0.67,control[select],1,1,0)\ndraw_set_font(fntMenu)\n"))
_controls_draw = _do(
    ('or move[select]="Aim" {', f'or move[select]="Aim" or ({NEW} and (move[select]="Look" or move[select]="Lock")) {{'),
    (_PLAYER, _PLAYER + _CURSOR))

# Вибір глави, стовпчик подробиць (порт, 0x600150): усі рядки — від одного лівого краю, число й літера оцінки — одразу за своїм словом, скільки б
# воно не займало. Для англійських слів це ті самі місця, що в exe (число — на 3 пікселі правіше). DEVIATION(D-105): порт показує 399 пікселів, а
# обрізаний екран — 320. Тож довге питання — у два рядки (між значками й назвою рівня), а стовпчик із довгим підписом рекорду — лівіше, разом зі
# значками маски й літери з Draw. Про вступ порт не питає в лікарні й на бонусних рівнях (0x600150: select=12, select>=20). _INFO_X — край стовпчика, коли він став на місце.
_INFO_X = 233
_INFO_DX = f'hm_over(string_width("HIGHSCORE:")+string_width(" 000000"),{_INFO_X})'
_PORT = f"({NEW} or hm_lang()>0)"
_INFO = f"""if addx<0 {{
if {_PORT} {{
var hm_x,hm_y,hm_dx,hm_s;
draw_set_font(fntDate)
draw_set_halign(fa_left)
draw_set_valign(fa_top)
hm_dx={_INFO_DX}
hm_x=550+addx*3.3-hm_dx
if global.highscore[select]>0 hm_s=string(global.highscore[select]) else hm_s="-"
draw_set_color(c_yellow)
draw_text(hm_x,92,"HIGHSCORE:")
draw_set_color(c_white)
draw_text(hm_x+string_width("HIGHSCORE:")+string_width(" "),92,hm_s)
draw_set_color(c_lime)
draw_text(hm_x,106,"GRADE:")
hm_y=string_width("GRADE: ")
if global.highscore[select]>0 hm_s=scrNumberToGrade(global.grade[select]) else hm_s="-"
draw_set_font(fntGradeSmall)
draw_set_color(c_red)
draw_text(hm_x+hm_y,93,hm_s)
if hm_upd(22) and (select=12 or select>19) nothing=1 else {{
draw_set_font(fntDate)
draw_set_color(c_yellow)
hm_s=hm_wrap_to("START WITH INTRO:",{_INFO_X}-hm_dx)
hm_y=140 if string_height(hm_s)>string_height("0") hm_y=135
hm_y=hm_text_pitch(hm_x,hm_y,hm_s,12)-2
if intro=1 draw_set_color(c_white) else draw_set_color(c_gray)
draw_text(hm_x,hm_y,"YES")
draw_set_color(c_gray)
draw_text(hm_x+string_width("YES"),hm_y,"/")
if intro=0 draw_set_color(c_white) else draw_set_color(c_gray)
draw_text(hm_x+string_width("YES/"),hm_y,"NO")
}}
}} else {{
"""
_info = _do(("if addx<0 {\nif global.highscore", _INFO + "if global.highscore"), ('+string_width("YES/"),150,"NO")\n', '+string_width("YES/"),150,"NO")\n}\n'))
_info_icons = _do(("currentmask=scrLevelGetMask(select)\n", f"currentmask=scrLevelGetMask(select)\nvar hm_dx; hm_dx=0 if {_PORT} {{draw_set_font(fntDate) hm_dx={_INFO_DX}}}\n"),
                  ("400+156+addx*3.3", "400+156+addx*3.3-hm_dx", 4))

# Дата перед квартирою (й відмотана назад): 100 разів малюється поверх себе самої без очищення. Шрифти exe мають лише повністю прозорі й повністю
# непрозорі пікселі, тож це не помітно; у шрифтах порту краї літер напівпрозорі й накопичувались до суцільних — текст жирнів і зливався (автор,
# 2026-12-30). У самому порту цих заставок немає: sleep і screen_refresh там порожні (0x82b900 → 0x40bfd0).
_FRESH = "if hm_lang()>0 draw_clear(c_black)\n"
_DATE = "draw_set_color(merge_color(c_black,c_gray,i*(1/60)))\n"
_REWIND = "draw_surface_ext(surf,0,0,1,1,0,merge_color(c_black,c_white,i*(1/60)),1)\nif i<60 i+=1\n"

SCRIPTS = {
    "scrShowDate": _do((_DATE, _FRESH + _DATE)),
    "scrXboxMenuUp": _up, "scrXboxMenuDown": _down, "scrXboxMenuStart": _enter, "scrXboxMenuQuit": _back,
    "scrXboxMenuLeft": _side("-"), "scrXboxMenuRight": _side("+"),
    "scrSaveVol": _do(("file_text_close(file)", f"if {HAS_MONO} {{file_text_writeln(file) "
                       "file_text_write_string(file,string(hm_mono()))}\n" f"if {HAS_SCREEN} or {HAS_LANG} {{file_text_writeln(file) "
                       "file_text_write_string(file,string(hm_screen()))}\n" f"if {HAS_LANG} {{file_text_writeln(file) "
                       "file_text_write_string(file,string(hm_lang()))}\nfile_text_close(file)")),
    "scrLoadVol": _do(("file_text_close(file)", f"if {HAS_MONO} {{file_text_readln(file) if !file_text_eof(file) "
                       "hm_mono(real(file_text_read_string(file)))}\n"
                       f"if {HAS_LANG} {{file_text_readln(file) file_text_readln(file) if !file_text_eof(file) "
                       "hm_lang(real(file_text_read_string(file)))}\nfile_text_close(file)")),
    "scrInitControls": _init_controls,
    "scrXboxControlsLeft": _do(("if select>0 select-=1 else select=14\n", f"if select>0 select-=1 else select=14+{_LAST}*{NEW}\n")),
    "scrXboxControlsRight": _do(("if select<14 select+=1 else select=0\n", f"if select<14+{_LAST}*{NEW} select+=1 else select=0\n")),
}
EVENTS = {
    ("objDateRewind", "Create"): _do((_REWIND, _FRESH + _REWIND)),
    ("objTitle", "Create"): _tail("i=hm_card_ask() if i>0 {level=5 select=i-1 presstart=1}"),
    ("objTitle", "Step"): _then(_title_step, _main_rows),
    ("objTitle", "Draw"): _do(("if select=3 room=rmBandCredits\n", f"if select=3 room=rmBandCredits if select=4 and level=0 and {ACH_MAIN} {{hm_ach_open() room=rmControls}}\n")),
    ("objShowControls", "Create"): lambda s, w: "hm_ach_enter()\n" + s,
    ("objShowControls", "Alarm[1]"): lambda s, w: f"if {ACH_SCREEN} exit\n" + s,   # показ дій зі зброєю
    ("objTitle", "KeyPress:'W'"): _up, ("objTitle", "KeyPress:'S'"): _down, ("objTitle", "KeyPress:vk_enter"): _enter,
    ("objTitle", "KeyPress:vk_escape"): _back, ("objTitle", "KeyPress:'D'"): _key, ("objTitle", "KeyPress:'A'"): _key,
    ("objShowControls", "Step"): _then(_controls_step, lambda s, w: _ACH_STEP + s),
    ("objShowControls", "Draw"): _then(_controls_draw, _ach_draw),
    # перепризначення клавіш — екран exe з назвами клавіш; значки PS ним не правляться
    ("objShowControls", "KeyPress:vk_enter"): _do(("if select=0 or select=14 {", f"if (select=0 or select=14) and !{NEW} {{")),
    ("objLevelSelect", "Step"): _then(_do(*_stick("y", 5000, MENU_THRESHOLD)), _info),
    ("objLevelSelect", "Draw"): _info_icons,
    ("objMaskMenu", "Step"): _do(*_stick("y", 5000, MENU_THRESHOLD)),
    ("objPause", "Step"): _do(*_stick("y", 5000, MENU_THRESHOLD)),
}


def apply(script_src: dict, objects: list) -> None:
    _apply_scripts(script_src, SCRIPTS)
    _apply_events(objects, EVENTS)
