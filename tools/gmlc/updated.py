"""Накладка режиму «Updated» (рішення 6, D-73): механіки порту Abstraction Games, яких немає в GML exe.

Скрипти будуються під час збірки з GML копії користувача (build/extracted) — у git лежать лише правила
перетворення й наш власний фрагмент поведінки, відновленої реверсом HotlineGL.exe (docs/UPDATED_PORT.md:
числа й семантика, код порту не копіюється).

○ (кнопка B XInput, getid(12)) — «покласти зброю»: у порту обробник геймпада гравця з засувкою викликає
функцію, що повторює другу частину scrPlayerPickUp (від `release=0` до циклу `with objWeapon` включно), але
замість кидка на початку кладе зброю ліворуч, а `global.exposed=1` і перерахунку `noweapon` не робить.
Опорні рядки GML перевіряються дослівно: якщо дані гри інші — генерація зупиняється з помилкою.

Приціл під час захоплення цілі (R3): у порту в Draw усіх чотирьох ефекторів (реверс HotlineGL.exe, аналоги
0x5d7d50, 0x5dd230, 0x5e6050, 0x5eb470) колір основного прицілу — `instance_exists(global.enemy) ? c_red : c_white`
(глобальні сталі порту 0xff і 0xffffff), а `draw_set_blend_mode(bm_add)` перед ним прибрано: після тіні одразу
друге малювання, потім bm_normal (кодування режимів у порту: 0 normal, 1 add, 2 subtract; послідовність режимів
у функціях збігається з GML exe без цього bm_add). Режим перемикає global.hm_updated, який ставить рантайм
(розкладка PS — Updated), тож розкладка exe малює приціл, як у GML exe.

Restart у меню паузи (docs/UPDATED_PORT.md, «Restart у меню паузи»): у порту між Puzzle і Quit є пункт Restart —
перехід у кімнату, де було меню маски (або в першу кімнату рівня без вибору маски). Накладка PAUSE_* і позначки
RESTART_* нижче; скільки пунктів і чи доступний Restart, відповідають вбудовані функції рантайму (runtime.c).
"""

import re
DROP_SCRIPT = "scrUpdatedDrop"

# Наш фрагмент (числа — реверс HotlineGL.exe): ліворуч = dir+90, зсув 8, напрямок dir+70+random(40), швидкість 1+random(2).
_DROP = """if sprite_index=sprPWalkUnarmed nothing=1 else {
my_id=instance_create(objPlayer.x+lengthdir_x(8,dir+90),objPlayer.y+lengthdir_y(8,dir+90),objWeaponThrow)
my_id.image_index=lastweapon
my_id.direction=dir+70+random(40)
my_id.speed=1+random(2)
my_id.ammo=lastammo
sprite_index=sprPWalkUnarmed
}"""

# Обробник у scrXboxPlayerMouse — як у порту: засувка pressb, виклик лише на фронті натискання.
_B_HANDLER = """
if checkbutton(0,getid(12)) {
if pressb=0 {
pressb=1
%s()
}
} else pressb=0
""" % DROP_SCRIPT


# DEVIATION(D-71): вікно в rmHotelSuite — єдина взаємодія всередині бойового скрипта — scrXboxPlayerShoot (RT) сам перевіряє, чи
# гравець біля вікна, і тоді створює objPlayerOpenWindow замість удару. У розкладці PS взаємодія — ×, тож × біля цього
# вікна викликає той самий скрипт; умова — дослівно з нього (_WINDOW_COND), інакше × ще й бив би. exit — щоб те саме × не
# пішло далі в scrKillShield. quit — змінна самого scrXboxPlayerShoot (він починає з quit=0): нових змінних немає.
WINDOW_FLAG = "hm_x_window()"   # розкладка PS і не відтворення старого запису (padmap.c)
_WINDOW_COND = ("if room=rmHotelSuite {", "with objWindowV {", "if x=480 {", "if y=256 {",
                "if sprite_index=sprWindowSill nothing=1 else {", "if place_meeting(x-16,y,objPlayer) {")
_WINDOW_HANDLER = """if room=rmHotelSuite and %s {
if checkbutton(0,getid(11)) {
quit=0
with objWindowV {
if x=480 {
if y=256 {
if sprite_index=sprWindowSill nothing=1 else {
if place_meeting(x-16,y,objPlayer) other.quit=1
}
}
}
}
if quit=1 {
scrXboxPlayerShoot()
exit
}
}
}
""" % WINDOW_FLAG


# Імена з globalvar, які в порту лишаються змінними інстанса (реверс HotlineGL.exe): check літери puzzle — змінна 0x6c самого
# інстанса (0x6f4ff4: push 0x6c; mov ecx,[ebp+8]; call 0x8cf370), а myx / myy — завжди глобальні 0x1f / 0x20 (0x4be0a6 та ін.:
# mov ecx,0xfffcd8; call 0x407890). Без цього після першого scrGoGetWeapon літера лягала б у комірку, лише якщо вона остання.
OWN_VARS = ("check",)

UPDATED_FLAG = "global.hm_updated"   # ставить рантайм (runtime.c: gm_init) — 1 у розкладці PS

# Рух гравця від нахилу стіка (реверс HotlineGL.exe, docs/UPDATED_PORT.md, «Рух гравця від нахилу стіка»).
# Аналог scrXboxPlayerMove у порту в обох гілках (маска з інвертованим керуванням і звичайна) замість чотирьох
# блоків «стік за порогом → розгін 0.5» має: ті самі чотири блоки з умовою «натиснута хрестовина» (getid 1–4) і
# потім s = myspeed / ±32768, якщо point_distance(0,0,стік) > 12000 — складові швидкості = вісь · s (Y зі зміною
# знака). Гальмування — як в exe, але не тоді, коли натиснута хрестовина вздовж цієї осі.
MOVE_SCRIPT = "scrXboxPlayerMove"
MOVE_DEADZONE = 12000      # 0xab8490 (12000.0), порівняння з point_distance (0x8bd140)
MOVE_SCALE = 32768         # 0x707920(myspeed, ±0x8000) — ділення (fidiv)
# поріг exe → кнопка хрестовини порту (getid.gml: 1 вгору, 2 вниз, 3 ліворуч, 4 праворуч); порядок блоків — як в exe
_DPAD = {("x", ">"): 4, ("x", "<"): 3, ("y", ">"): 1, ("y", "<"): 2}
_DECEL_DPAD = {"x": (3, 4), "y": (2, 1)}   # 0x83c263 / 0x83c331, 0x83c659 / 0x83c72a
STICK_X, STICK_Y = "hm_stick_x(0)", "hm_stick_y(0)"   # фізичний стік без хрестовини (padmap.c), як у порту
# прапорець режиму — вбудованою функцією, а не global.hm_updated: нова перша згадка глобальної змінної в скрипті,
# що транспілюється раніше, зсунула б нумерацію глобальних, а з нею — хеші стану всіх записів (.rec) і журналів
MOVE_FLAG = "hm_analog_move()"   # розкладка PS і не відтворення запису v1 (padmap.c)
CROSSHAIR_OBJECTS = ("objEffector", "objEffectorHouse", "objEffectorHospital", "objEffectorInstant")


class UpdatedError(RuntimeError):
    pass


def _index(lines, text, start=0, what=""):
    for i in range(start, len(lines)):
        if lines[i].strip() == text:
            return i
    raise UpdatedError(f"накладка Updated: у {what} не знайдено рядок {text!r}")


def _startswith(lines, prefix, start=0, what=""):
    for i in range(start, len(lines)):
        if lines[i].strip().startswith(prefix):
            return i
    raise UpdatedError(f"накладка Updated: у {what} не знайдено рядок, що починається з {prefix!r}")


def make_drop_script(pickup_src: str) -> str:
    """scrPlayerPickUp (GML копії) → scrUpdatedDrop."""
    w = "scrPlayerPickUp"
    lines = pickup_src.replace("\r\n", "\n").split("\n")
    a = _index(lines, "release=0", 0, w)
    exposed = _index(lines, "global.exposed=1", a, w)
    test0 = _index(lines, "global.test=0", exposed, w)
    noweapon = _startswith(lines, "if sprite_index=sprPWalkUnarmed or sprite_index=sprPAttackPunch noweapon=1", test0, w)
    with_w = _index(lines, "with objWeapon {", noweapon, w)
    end = _startswith(lines, "if noweapon=1 global.test=4", with_w, w)
    if not (a < exposed < test0 < noweapon < with_w < end):
        raise UpdatedError("накладка Updated: несподіваний порядок рядків у scrPlayerPickUp")
    out = lines[a:exposed] + lines[exposed + 1:test0] + [_DROP] + [lines[test0]] + lines[test0 + 1:noweapon] \
        + lines[noweapon + 1:end]
    return "\n".join(out) + "\n"


def apply(script_src: dict) -> list:
    """Додає / змінює скрипти на місці. Повертає імена нових скриптів (їм потрібні нові індекси)."""
    for need in ("scrPlayerPickUp", "scrXboxPlayerMouse", "scrInitXboxButtons", "scrXboxPlayerShoot", MOVE_SCRIPT):
        if need not in script_src:
            raise UpdatedError(f"накладка Updated: немає скрипта {need}")
    if DROP_SCRIPT in script_src:
        raise UpdatedError(f"накладка Updated: скрипт {DROP_SCRIPT} уже існує в даних гри")
    script_src[DROP_SCRIPT] = make_drop_script(script_src["scrPlayerPickUp"])
    shoot = [x.strip() for x in script_src["scrXboxPlayerShoot"].replace("\r\n", "\n").split("\n") if x.strip()]
    if tuple(shoot[:7]) != ("quit=0",) + _WINDOW_COND:
        raise UpdatedError("накладка Updated: умова вікна в scrXboxPlayerShoot інша")
    script_src["scrXboxPlayerMouse"] = _WINDOW_HANDLER + script_src["scrXboxPlayerMouse"].rstrip("\n") + "\n" + _B_HANDLER
    script_src["scrInitXboxButtons"] = script_src["scrInitXboxButtons"].rstrip("\n") + "\npressb=0\n"
    script_src[MOVE_SCRIPT] = make_move(script_src[MOVE_SCRIPT])
    return [DROP_SCRIPT]


def make_crosshair_draw(draw_src: str, what: str = "Draw") -> str:
    """Draw ефектора (GML копії): тінь c_black 0.5 → bm_add → приціл c_white 1 → bm_normal.
    У режимі Updated — без bm_add, колір c_red, якщо захоплено ціль (instance_exists(global.enemy))."""
    lines = draw_src.replace("\r\n", "\n").split("\n")
    adds = [i for i, x in enumerate(lines) if x.strip() == "draw_set_blend_mode(bm_add)"]
    if len(adds) != 1:
        raise UpdatedError(f"накладка Updated: у {what} очікувався один draw_set_blend_mode(bm_add), знайдено {len(adds)}")
    i = adds[0]
    shadow, main, normal = lines[i - 1].strip(), lines[i + 1].strip(), lines[i + 2].strip()
    if not (shadow.startswith("draw_sprite_ext(sprite_index,image_index,") and shadow.endswith(",c_black,0.5)")):
        raise UpdatedError(f"накладка Updated: у {what} перед bm_add немає тіні прицілу")
    if not (main.startswith("draw_sprite_ext(sprite_index,image_index,") and main.endswith(",c_white,1)")):
        raise UpdatedError(f"накладка Updated: у {what} після bm_add немає прицілу c_white")
    if normal != "draw_set_blend_mode(bm_normal)":
        raise UpdatedError(f"накладка Updated: у {what} після прицілу немає bm_normal")
    red = main[: -len(",c_white,1)")] + ",c_red,1)"
    block = [
        f"if {UPDATED_FLAG} {{",
        f"if instance_exists(global.enemy) {red} else {main}",
        "} else {",
        lines[i],
        lines[i + 1],
        "}",
    ]
    return "\n".join(lines[:i] + block + lines[i + 2:])


def apply_objects(objects: list) -> None:
    """Змінює на місці код подій Draw ефекторів (objects.json копії)."""
    found = set()
    for o in objects:
        if o.get("name") not in CROSSHAIR_OBJECTS:
            continue
        for e in o["events"]:
            if e["type"] != "Draw":
                continue
            code = [a for a in e["actions"] if a["kind"] == 7 and a["args"]]
            if len(code) != 1:
                raise UpdatedError(f"накладка Updated: Draw {o['name']} — очікувалась одна дія з кодом")
            code[0]["args"][0] = make_crosshair_draw(code[0]["args"][0], f"Draw {o['name']}")
            found.add(o["name"])
    missing = set(CROSSHAIR_OBJECTS) - found
    if missing:
        raise UpdatedError(f"накладка Updated: немає Draw у {sorted(missing)}")


# ---- Restart у меню паузи (реверс HotlineGL.exe: objPause 0x5f7950 / 0x5f7e60 / 0x5fac60, 0x84b1c0, 0x84b380, 0x84b500,
# сама дія — 0x8c4ef0). hm_pause_items() — 4 у розкладці PS, інакше 3; hm_restart_item(i) — 0 не Restart, 1 доступний,
# 2 сірий (кімнати немає). Глобальні змінні скидаються в подіях objPause, а не в скрипті: згадка в скрипті зсунула б
# їхню нумерацію (хеші стану).
_RESTART_DO = """global.maskload=0
global.maskon=0
global.maskindex=0
global.loaded=0
global.paused=0
if file_exists(working_directory+"\\mask.tmp") file_delete(working_directory+"\\mask.tmp")
scrResetScore()
ds_list_clear(global.bonuslist)
global.currentsong=hm_level_song(global.currentsong,1)
sxeasy_setVolume(1)
hm_restart_go()"""


def _swap(src, pairs, what):
    """Дослівні заміни з перевіркою кількості: [(було, стало, скільки разів)]."""
    src = src.replace("\r\n", "\n")
    for a, b, n in pairs:
        if src.count(a) != n:
            raise UpdatedError(f"накладка Updated: у {what} очікувалось {n} × {a!r}, знайдено {src.count(a)}")
        src = src.replace(a, b)
    return src


def _pause_quit(src, what):
    return _swap(src, [("if select=2 {if on=1 fade=1}", "if select=hm_pause_items()-1 {if on=1 fade=1}", 1)], what)


def _pause_up(src, what):   # 0x84b1c0: сірий Restart пропускається вгору, потім — сірий Puzzle
    return _swap(src, [("if select>0 select-=1 else select=2\n",
                        "if select>0 select-=1 else select=hm_pause_items()-1\nif hm_restart_item(select)=2 select=1\n", 1)], what)


def _pause_down(src, what):   # 0x84b500: спершу Puzzle, потім Restart
    return _swap(src, [("if select<2 select+=1 else select=0", "if select<hm_pause_items()-1 select+=1 else select=0", 1),
                       ("if select=1 and test=1 select=2",
                        "if select=1 and test=1 select=2\nif hm_restart_item(select)=2 select=3", 1)], what)


PAUSE_SCRIPTS = {"scrXboxPauseStart": _pause_quit, "scrXboxPauseUp": _pause_up, "scrXboxPauseDown": _pause_down}

_after = lambda line: lambda src, what: src.rstrip() + "\n" + line + "\n"
_before = lambda line: lambda src, what: line + "\n" + src
# (об'єкт, подія) → перетворення коду
PAUSE_EVENTS = {
    ("objPause", "Create"): lambda s, w: _swap(s, [(
        'choice[2]="Quit"', 'choice[2]="Quit"\nif hm_pause_items()=4 {choice[3]=choice[2] choice[2]="Restart"}', 1)], w),
    ("objPause", "Step"): lambda s, w: _swap(s, [
        ("scrXboxPauseStart()", "if state=0 and hm_restart_item(select)=1 {\n" + _RESTART_DO + "\n} else scrXboxPauseStart()", 1),
        ("repeat (3) {", "repeat (hm_pause_items()) {", 1),
        ("if test=1 and i=1 draw_set_color(", "if (test=1 and i=1) or hm_restart_item(i)=2 draw_set_color(", 2)], w),
    ("objPause", "Mouse:GlobalLeftPressed"): lambda s, w: _swap(_pause_quit(s, w), [
        ("if global.xbox=1 exit\n", "if global.xbox=1 exit\nif state=0 and hm_restart_item(select)=1 {\n" + _RESTART_DO + "\nexit\n}\n", 1)], w),
    ("objPause", "KeyPress:'W'"): _pause_up,
    ("objPause", "KeyPress:'S'"): _pause_down,
    # кімната рівня (0x26f порту): меню маски — його кімната; заставка й екран оцінки — немає
    # DEVIATION(D-71): × після Restart ще затиснута — без засувки меню маски одразу взяло б першу маску (у порту Create
    # теж починає з presstart=0: 0x84df10). Засувка знімається, щойно кнопку відпущено (Step).
    ("objMaskMenu", "Create"): _after("hm_restart_room(1)\nif hm_pause_items()=4 presstart=1"),
    ("objTitle", "Create"): _after("hm_restart_room(0)"),
    ("objScoreDetails", "Create"): _after("hm_restart_room(0)"),
    # пісня рівня (0x2a3 порту) — та, що грає на назві глави; у порту — перша дія Create
    ("objLevelTitle", "Create"): _before("hm_level_song(global.currentsong)"),
    ("objMCLevelTitle", "Create"): _before("hm_level_song(global.currentsong)"),
    ("objHospitalTitle", "Create"): _before("hm_level_song(global.currentsong)"),
}
# рівні без меню маски: порт запам'ятовує кімнату в її коді створення (таблиця кодів кімнат порту, файл. зсув 0x790228)
RESTART_ROOMS = ("rmNoodleShop", "rmHospitalTopFloor", "rmArcadeDownstairs", "rmPhoneHomEntranceBiker", "rmJanitors")


def apply_pause(script_src: dict, objects: list, rooms: list) -> None:
    _apply_scripts(script_src, PAUSE_SCRIPTS)
    _apply_events(objects, PAUSE_EVENTS)
    left = set(RESTART_ROOMS)
    for rm in rooms:
        if rm["name"] in left:
            rm["creation_code"] = "hm_restart_room(1)\n" + rm["creation_code"]
            left.discard(rm["name"])
    if left:
        raise UpdatedError(f"накладка Updated: немає кімнат {sorted(left)}")


# ---- Огляд і захоплена ціль (D-87; реверс HotlineGL.exe, docs/UPDATED_PORT.md, «Огляд і захоплення цілі») ----
# AIM_FLAG — розкладка PS і не відтворення запису до версії 8 (padmap.c). Засувка стіка — presslstick: scrInitXboxButtons її
# створює, а гра ніде не читає, тож нових змінних інстанса (і зсуву хешів стану) немає.
AIM_FLAG = "hm_upd_aim()"
LOCK_SCRIPT, NEAREST_SCRIPT = "scrUpdatedLockSwitch", "scrUpdatedNearest"
# 0x8bfde0 і 0x800d00: ті самі 12 об'єктів для першого захоплення і для перемикання (в exe — перші шість)
LOCK_OBJECTS = ("objEnemy", "objEnemyIdle", "objEHideM16", "objBoss", "objPanther", "objMiscEnemy", "objHobo", "objWorker",
                "objEmployee", "objESubwayStatic", "objCEO", "objPlayerBoss")
LOCK_STICK = 22500        # 0x85f010: |x| або |y| правого стіка
# Наступна ціль: промінь від поточної в напрямку стіка; лише ті, що попереду (скалярний добуток > 0); найближча до ПРОМЕНЯ
# (квадрат відстані до нього, менший за 1e6), а не до поточної цілі.
# DEVIATION(D-87): поки затиснуто L2 (огляд), стік лише рухає камеру — ціль не перемикається (рішення автора 2026-12-22; у порту
# перемикає й тоді). Засувка при цьому зведена: після відпускання L2 нахилений стік цілі не змінить, доки не повернеться в центр.
_LOCK_SWITCH = """if hm_lock_hold() presslstick=1 else if abs(rightthumb_x(0))>%d or abs(rightthumb_y(0))>%d {
if presslstick=0 {
if instance_exists(global.enemy) {
var lx,ly,lk,lb,lp,ex,ey,dot,perp;
lx=rightthumb_x(0)/32768
ly=-rightthumb_y(0)/32768
lk=1/sqrt(lx*lx+ly*ly)
lx*=lk
ly*=lk
lb=1000000
lp=-1234
ex=global.enemy.x
ey=global.enemy.y
%s
if lp!=-1234 global.enemy=lp
}
presslstick=1
}
} else presslstick=0
""" % (LOCK_STICK, LOCK_STICK, "\n".join("""with %s {
if id!=global.enemy {
dot=(x-ex)*lx+(y-ey)*ly
if dot>0 {
perp=(x-ex)*(x-ex)+(y-ey)*(y-ey)-dot*dot
if perp<lb {lb=perp lp=id}
}
}
}""" % o for o in LOCK_OBJECTS))
_NEAREST = "var lb,lp,ld;\nlb=1000000000\nlp=-1234\n" + "\n".join("""with %s {
ld=point_distance(global.mousex,global.mousey,x,y)
if ld<lb {lb=ld lp=id}
}""" % o for o in LOCK_OBJECTS) + "\nreturn lp\n"
_LOCK_FIRST = ("global.enemy=scrInstanceNearestExt(global.mousex,global.mousey,objEnemy,objEnemyIdle,objEHideM16,objBoss,objPanther,"
               "objMiscEnemy)")
# звуки порту (overlay_assets.SOUNDS): 0x85f970 — ціль знято (кнопкою або грою: objEnemyFat 0x540cca, objInspector 0x51fcdf), 0x85f930 — ціль
# захоплено; перемикання стіком мовчить. Захоплення середньою кнопкою миші (є в порту) — без звуку: на PS2 миші немає.
_RELEASE = f"if {AIM_FLAG} sound_play(sndRelease)"
AIM_SCRIPTS = {
    "scrXboxPlayerLockOn": lambda s, w: _swap(s, [
        ("if instance_exists(global.enemy) { global.enemy=-1234 exit}", f"if instance_exists(global.enemy) {{ {_RELEASE} global.enemy=-1234 exit}}", 1),
        (_LOCK_FIRST, f"if {AIM_FLAG} global.enemy={NEAREST_SCRIPT}() else {_LOCK_FIRST}", 1),
        ("if !instance_exists(global.enemy) global.enemy=-1234\n",
         f"if !instance_exists(global.enemy) global.enemy=-1234 else if {AIM_FLAG} sound_play(sndLock)\n", 1)], w),
    # у порту перемикання є лише в цих двох обробниках (0x837ce0, 0x830fb0); з живим щитом (0x8386b0) — немає
    "scrXboxPlayerMouse": lambda s, w: s.rstrip() + f"\nif {AIM_FLAG} {LOCK_SCRIPT}()\n",
    "scrXboxBikerMouse": lambda s, w: s.rstrip() + f"\nif {AIM_FLAG} {LOCK_SCRIPT}()\n",
}


def _look(factor):   # камера з кнопкою огляду: 0.006 / 0.004 замість 0.0045 / 0.003, маска 7 — удвічі далі й на геймпаді
    # hm_look_x / hm_look_y (draw.c) — DEVIATION(D-87): якщо режим екрана обрізає край (D-80), зсув менший — щоб гравця було там видно
    old = "viewx=objPlayer.x+rightthumb_x(0)*0.0045\nviewy=objPlayer.y-rightthumb_y(0)*0.003\n"
    new = f"viewx=objPlayer.x+hm_look_x(rightthumb_x(0)*0.006,{factor})\nviewy=objPlayer.y-hm_look_y(rightthumb_y(0)*0.004,{factor})\n"
    return lambda s, w: _swap(s, [(old, f"if {AIM_FLAG} {{\n{new}}} else {{\n{old}}}\n", 1)], w)


AIM_EVENTS = {(o, "Step"): _look("factor") for o in ("objPlayerMouse", "objPlayerBiker", "objPlayerHospital", "objPlayerMouseHouse",
                                                     "objPlayerBikerHouse")}
AIM_EVENTS["objPlayerShieldMouse", "Step"] = _look("(1+(global.maskindex=7))")   # в exe тут немає factor
for _o in ("objEnemyFat", "objInspector"):
    AIM_EVENTS[_o, "Step"] = lambda s, w: _swap(s, [("if global.enemy=id global.enemy=-1234\n",
                                                     f"if global.enemy=id {{global.enemy=-1234 {_RELEASE}}}\n", 1)], w)
# стрілка на краю екрана до захопленої цілі (0x860ae0): у порту — лише objEffector, після прицілу й перед інтерфейсом. DEVIATION(D-87):
# у нас — одразу після інтерфейсу, інакше плашки рахунку й патронів її закривають (автор, 2026-12-22). hm_lock_arrow лишає проєкцію
# view, тож далі відновлюється та, яку поставив scrScoreDrawStory
AIM_EVENTS["objEffector", "Draw"] = lambda s, w: _swap(s, [(
    "\nscrScoreDrawStory()\n",
    f"\nscrScoreDrawStory()\nif {AIM_FLAG} {{if instance_exists(global.enemy) {{hm_lock_arrow(global.mousex,global.mousey) "
    "d3d_set_projection_ortho(0,0,view_wview[0],view_hview[0],0)}}\n", 1)], w)


def apply_aim(script_src: dict, objects: list) -> list:
    """→ імена нових скриптів"""
    for n in (LOCK_SCRIPT, NEAREST_SCRIPT):
        if n in script_src:
            raise UpdatedError(f"накладка Updated: скрипт {n} уже існує в даних гри")
    _apply_scripts(script_src, AIM_SCRIPTS)
    _apply_events(objects, AIM_EVENTS)
    script_src[LOCK_SCRIPT], script_src[NEAREST_SCRIPT] = _LOCK_SWITCH, _NEAREST
    return [LOCK_SCRIPT, NEAREST_SCRIPT]


# «STAGE CLEAR», коли хтось ще повзе (запит автора 2026-12-21). В аналогах Step objPlayerMouse (0x46c6e8…0x46c73c) і objPlayerBiker
# порт рахує живих без objECrawl; в objPigButcher (0x45a644…) — з ним, як exe. Друге «STAGE CLEAR» після добивання виходить саме:
# objPAttackSnap перестворює гравця, і clear знову 0. objEHideM16 і objEBullet, яких порт теж не рахує, лишаємо, як в exe: інакше
# рівень було б «зачищено» до появи схованих ворогів (rmHouse5Upstairs). hm_crawl_alive(n) — n або 0 (padmap.c)
_CRAWL = "instance_number(objKnockedOut)+instance_number(objECrawl)+instance_number(objMiscEnemy)+instance_number(objBoss)"
CLEAR_EVENTS = {(o, "Step"): lambda s, w: _swap(s, [(_CRAWL, _CRAWL.replace("instance_number(objECrawl)",
                "hm_crawl_alive(instance_number(objECrawl))"), 1)], w) for o in ("objPlayerMouse", "objPlayerBiker")}


def apply_clear(objects: list) -> None:
    _apply_events(objects, CLEAR_EVENTS)


# Заставка Abstraction Games між Devolver і Dennaton (запит автора 2026-12-22; реверс — docs/UPDATED_PORT.md). У порту це окрема
# кімната 171 (порядок 97, 171, 93, 1) з objAbstraction: Create (0x654c70) — ті самі fade=0, amount=0, alarm[0]=110, Draw (0x654d10)
# збігається з objDevolver (0x653de0), інший лише спрайт. DEVIATION(D-94): у нас — друга фаза objDevolver, без нової кімнати, щоб
# номери кімнат і старі записи вводу лишились ті самі. draw.c: hm_logo_sprite(s) — спрайт поточної фази, hm_logo_next() — 1, якщо
# починається друга
_LOGO_DRAW = "draw_sprite_ext(%s,0,room_width/2,room_height/2,1/3,1/3,0,c_white,1)"
LOGO_EVENTS = {("objDevolver", "Draw"): lambda s, w: _swap(s, [
    (_LOGO_DRAW % "sprDevolver", _LOGO_DRAW % "hm_logo_sprite(sprDevolver)", 1),
    ("\nroom_goto_next()\n", "\nif hm_logo_next() {fade=0 amount=0 alarm[0]=110} else room_goto_next()\n", 1)], w)}


# Літера puzzle: глибина об'єкта 798 у порту −4, в exe −2 (hotline_objects.bin) — не ховається під предметами. hm_upd_rest() — 0 у записах до версії 15
def apply_letter(objects: list) -> None:
    _apply_events(objects, {("objLetter", "Create"): lambda s, w: s.rstrip() + "\nif hm_upd_rest() depth=-4\n"})


def apply_logo(objects: list) -> None:
    _apply_events(objects, LOGO_EVENTS)


def _apply_events(objects: list, table: dict) -> None:
    done = set()
    for o in objects:
        for e in o["events"]:
            key = (o.get("name"), e["name"])
            if key not in table:
                continue
            code = [a for a in e["actions"] if a["kind"] == 7 and a["args"]]
            if len(code) != 1:
                raise UpdatedError(f"накладка Updated: {key} — очікувалась одна дія з кодом")
            code[0]["args"][0] = table[key](code[0]["args"][0].replace("\r\n", "\n"), " ".join(key))
            done.add(key)
    if done != set(table):
        raise UpdatedError(f"накладка Updated: немає подій {sorted(set(table) - done)}")


def _apply_scripts(script_src: dict, table: dict) -> None:
    for name, fn in table.items():
        if name not in script_src:
            raise UpdatedError(f"накладка Updated: немає скрипта {name}")
        script_src[name] = fn(script_src[name], name)


_STICK_IF = re.compile(r"^if leftthumb_([xy])\(0\)([<>])(-?\d+)\s*\{$")


def _move_branch(lines, a, b, sign, what):
    """Тіло гілки lines[a:b] (лише чотири блоки «if leftthumb_… {» / тіло / «}») → тіло з вибором режиму Updated."""
    dpad = []
    i = a
    n = 0
    while i < b:
        t = lines[i].strip()
        if not t:
            i += 1
            continue
        m = _STICK_IF.match(t)
        if not m or i + 2 >= b or lines[i + 2].strip() != "}":
            raise UpdatedError(f"накладка Updated: у {what} несподіваний рядок {t!r} у гілці стіка")
        axis, op = m.group(1), m.group(2)
        dpad += [f"if checkbutton(0,getid({_DPAD[(axis, op)]})) {{", lines[i + 1], "}"]
        n += 1
        i += 3
    if n != 4:
        raise UpdatedError(f"накладка Updated: у {what} очікувалось 4 блоки стіка, знайдено {n}")
    sc = f"(myspeed/{sign}{MOVE_SCALE})"
    analog = [
        f"if point_distance(0,0,{STICK_X},{STICK_Y})>{MOVE_DEADZONE} {{",
        f"myxspeed={STICK_X}*{sc}",
        f"myyspeed=-{STICK_Y}*{sc}",
        "}",
    ]
    return [f"if {MOVE_FLAG} {{"] + dpad + analog + ["} else {"] + lines[a:b] + ["}"]


def make_move(src: str) -> str:
    """scrXboxPlayerMove (GML копії) → рух Updated (за прапорцем режиму), без зміни поведінки exe."""
    w = MOVE_SCRIPT
    lines = src.replace("\r\n", "\n").split("\n")
    inv = _index(lines, "if global.maskindex=20 {", 0, w)
    els = _index(lines, "} else {", inv, w)
    end = None
    # кінець звичайної гілки: перший «}» після else, що не закриває блок стіка
    i = els + 1
    while i < len(lines):
        t = lines[i].strip()
        if _STICK_IF.match(t):
            i += 3
            continue
        if t == "}":
            end = i
            break
        if t:
            raise UpdatedError(f"накладка Updated: у {w} несподіваний рядок {t!r} у звичайній гілці")
        i += 1
    if end is None:
        raise UpdatedError(f"накладка Updated: у {w} немає кінця звичайної гілки")
    dx = _startswith(lines, "if leftthumb_x(0)<15000 and leftthumb_x(0)>-15000", end, w)
    dy = _startswith(lines, "if leftthumb_y(0)<10000 and leftthumb_y(0)>-10000", dx, w)
    out = list(lines)
    for k, axis in ((dy, "y"), (dx, "x")):
        t = out[k].rstrip()
        if not t.endswith("{"):
            raise UpdatedError(f"накладка Updated: у {w} умова гальмування {axis} не закінчується «{{»")
        b1, b2 = _DECEL_DPAD[axis]
        out[k] = t[:-1].rstrip() + f" and !({MOVE_FLAG} and (checkbutton(0,getid({b1})) or checkbutton(0,getid({b2})))) {{"
    normal = _move_branch(out, els + 1, end, "", w + " (звичайна гілка)")
    inverted = _move_branch(out, inv + 1, els, "-", w + " (гілка маски 20)")
    out = out[:inv + 1] + inverted + out[els:els + 1] + normal + out[end:]
    return "\n".join(out)
