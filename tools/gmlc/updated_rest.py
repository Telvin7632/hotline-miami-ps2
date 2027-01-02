"""Решта змін логіки Updated (R6.x, D-73): звірка всього коду порту з GML (docs/UPDATED_PORT.md, «Решта змін логіки»; там же — адреси).

Діє за hm_upd_rest() (padmap.c): розкладка PS і не запис вводу до версії 15; інакше — код exe дослівно. Нові змінні інстанса — лише
hm_…: codegen_c.py дає їм номери після всіх інших, а хеш стану враховує їх, коли вони присвоєні, тож старі записи збігаються.
"""

import re

from gmlc.updated import UpdatedError, _apply_events, _apply_scripts, _swap

ON = "hm_upd_rest()"
V22 = "hm_upd(22)"   # порядкова звірка 2026-12-30: ще й не запис вводу до версії 22
V20 = "hm_upd(20)"   # додане 2026-12-29: ще й не запис вводу до версії 20
NEW = "hm_upd(17)"   # те, що додано після play21: ще й не запис вводу до версії 17
# очки, вже нараховані за цього ворога (біти нижче); патрони кімнати вже × 1.33 (маска 10); знімок підлоги для двобою і чи його повернуто
# hm_hit — у пасажира метро влучили кулею чи кинутою зброєю
VARS = ("hm_scored", "hm_ammo", "hm_keep", "hm_back", "hm_hit")
PUNCH, DOOR, THROW, PICKUP, BALL = 1, 2, 4, 8, 16


def _do(*pairs):
    return lambda s, w: _swap(s, list(pairs), w)


def _chain(*fns):
    def run(s, w):
        for f in fns:
            s = f(s, w)
        return s
    return run


def _gate(old, new):
    """Рядки old — лише для exe, new — для Updated."""
    return old, f"if {ON} {{\n{new}}} else {{\n{old}}}\n", 1


# --- очки за одного ворога — раз за кожен прийом -------------------------------------------------------------------------------------
_SCORE = re.compile(r"my_id=instance_create\(x,y-12,objScore\)\n(?:.*\n)*?global\.kills\+=1\n")


def _score_once(flag, body="my_id"):
    """Блок «objScore … kills+=1» після оглушення — лише якщо цей прийом ще не рахувався; зброя падає завжди."""
    def run(s, w):
        m = [x for x in _SCORE.finditer(s) if s[:x.start()].endswith("with objEnemy if alert=1 global.test+=1\n")]
        if len(m) != 1:
            raise UpdatedError(f"накладка Updated: {w}: блоків очок {len(m)}")
        m = m[0]
        return s[:m.start()] + f"if hm_first({body},{flag}) {{\n" + m[0] + "}\n" + s[m.end():]
    return run


_BODY = _do(("my_id.type=object_index\n", "my_id.type=object_index\nhm_flags_copy(id,my_id)\n", 1))
_BODY_DOOR = _do(("my_id.type=other.object_index\n", "my_id.type=other.object_index\nhm_flags_copy(other.id,my_id)\n", 1))
_AMMO10 = f"if {ON} and global.maskindex=10 and global.maskon ammo=ceil(ammo*1.33)\n"
def _door(last):   # last — останній рядок, де двері дають патрони тому, хто сидів без діла
    return _chain(_BODY_DOOR, _score_once(DOOR), _do((last, last + _AMMO10, 1)))


_DANGER = _do(("if alert=1 global.etest=1", f"if alert=1 {{if hm_first(id,{PICKUP}) global.etest=1}}", 1))

# --- вороги --------------------------------------------------------------------------------------------------------------------------
_LINE = "if !scrCollisionLineExt(x,y,target.x,target.y,4,objSolid,objShootThrough,objDoorV) {\n"
_BARRIER = "".join(f" and collision_line(x,y,target.x,target.y,{o},1,1)<0" for o in ("objHorBarrier", "objVertBarrier"))


def _get_weapon(lines):
    return _do((_LINE, f"if !scrCollisionLineExt(x,y,target.x,target.y,4,objSolid,objShootThrough,objDoorV) and ({ON}=0 or (1{_BARRIER})) {{\n", lines),
               ("if instance_exists(target) my_id.ammo=target.ammo\n", "if instance_exists(target) my_id.ammo=target.ammo\nhm_flags_copy(id,my_id)\n", 1))


_BOUNCE = """if !place_free(x+hspeed*4,y+vspeed*4) {
if !place_free(x+hspeed*4,y) hspeed=-hspeed
if !place_free(x,y+vspeed*4) vspeed=-vspeed
}
"""
_CLEAVER = "if place_meeting(x+lengthdir_x(16,dir),y+lengthdir_y(16,dir),global.my_id) or place_meeting(x,y,global.my_id) global.test=1\n"
_CLEAVER_LINE = _do((_CLEAVER, f"if (place_meeting(x+lengthdir_x(16,dir),y+lengthdir_y(16,dir),global.my_id) and ({ON}=0 or "
                     "scrCollisionLineExt(x,y,x+lengthdir_x(8,dir),y+lengthdir_y(8,dir),4,objSolid,objDoorV,objDoorV)=0)) "
                     "or place_meeting(x,y,global.my_id) global.test=1\n", 1))


# --- постріл впритул до стіни: лінія до дула замість однієї точки ----------------------------------------------------------------------
_MUZZLE = re.compile(r"if place_meeting\(x\+lengthdir_x\(12,dir\),y\+lengthdir_y\(12,dir\),objSolid\) or "
                     r"place_meeting\(x\+lengthdir_x\(12,dir\),y\+lengthdir_y\(12,dir\),objDoorV\) \{\n")


def _shoot(s, w):
    s = s.replace("\r\n", "\n")
    m = list(_MUZZLE.finditer(s))
    if len(m) != 10:
        raise UpdatedError(f"накладка Updated: {w}: перевірок стіни {len(m)}")
    for x in reversed(m):   # кут — той самий, під яким зброя створює кулю
        a = re.search(r"x\+lengthdir_x\((?:16|20),dir-([0-9-]+)\),y\+lengthdir_y\((?:16|20),dir-\1\),objBullet\)", s[x.end():])[1]
        old = x[0][3:-3]
        s = (s[:x.start()] + f"if ({ON}=0 and ({old})) or ({ON} and scrCollisionLineExt(x,y,x+lengthdir_x(24,dir-{a}),"
             f"y+lengthdir_y(24,dir-{a}),4,objDoorV,objSolid,objSolid)) {{\n" + s[x.end():])
    return s


# --- яка зброя в руках: кадри добивання; хто сидить чи курить — випадкова, а в rmTrainstationEntrance лише холодна (2…5) --------------
_WEAPONS = {"sprPKnifeKill": 5, "sprPKillMachete": 18, "sprPKillBoilingPot": 23, "sprPKillSledgeHammer": 19, "sprPKillCrowbar": 17,
            "sprPBatKill": 4, "sprPPipeKill": 3, "sprPClubKill": 2, "sprPKillPot": 24, "sprPKillPan": 22, "sprPNightStickKill": 16}
_IDLE = ("if argument0=sprEIdlePeeStop or argument0=sprEIdlePee or argument0=sprEnemySit or argument0=sprEIdleSmoke or "
         "argument0=sprEStandGuard or argument0=sprEDrinking")


def _weapon_ext(s, w):
    s = _swap(s, [(_IDLE + " return round(random(6))\n", f"if {ON} {{\n{_IDLE} or argument0=sprEnemyRise {{\nw=round(random(6))\n"
                   "if w=0 ammo=24\nif w=1 ammo=6\nif w=6 ammo=2\nif room=rmTrainstationEntrance {if w<2 w=2 if w>5 w=5}\nreturn w\n}\n"
                   f"}} else {{\n{_IDLE} return round(random(6))\n}}\n", 1)], w)
    return f"var w;\nif {ON} {{\n" + "".join(f"if argument0={k} return {v}\n" for k, v in _WEAPONS.items()) + "}\n" + s


# --- маска 10: патрони × 1.33 — раз на кімнату, щойно маску вибрано чи прочитано після смерті -------------------------------------------
def _ammo():
    return f"if {ON} and global.maskindex=10 hm_mask_ammo()\n"


_PICKED = _do(("objPlayer.maskindex=select\n", "objPlayer.maskindex=select\n" + _ammo(), 1))

# --- плашки очок і патронів (порт 0x8238d0) та напис у домах (0x829110) ---------------------------------------------------------------
# зброя в руці, що тримає живий щит, — теж зброя: її патрони видно; маска 10 — магазин × 1.33, як і самі патрони
_SHIELD_AMMO = (("Uzi", ("",), 30), ("Scorpion", ("",), 20), ("Magnum", ("",), 6), ("DoubleBarrel", ("1", "2"), 2), ("Silencer", ("",), 13), ("MP5", ("",), 32))
_PLATE_AMMO = f"if {NEW} {{\n" + "".join(
    "if " + " or ".join(f"objPlayer.sprite_index=sprPHumanShield{n}{k}" for k in ("", *("Shoot" + x for x in shots))) + f" {{\nshowammo=1\nmaxammo={m}\n}}\n"
    for n, shots, m in _SHIELD_AMMO) + "if showammo=1 {if global.maskon=1 and global.maskindex=10 maxammo=ceil(maxammo*1.33)}\n}\n"

# підказка туторіалу зникає, щойно гравець зробив те, про що вона (hm_hint; updrest.c)
_AIM = 'if global.xbox=1 finishstring="[LEFT BUTTON] TO AIM" else finishstring="[SHIFT] TO AIM"'
_HINTS = _do(
    ("finish=1\n" + _AIM + "\n", "if hm_hint(0) {\nfinish=1\n" + _AIM + "\n}\n", 1),
    ("if instance_exists(objWeapon) {if global.xbox=1", "if instance_exists(objWeapon) and hm_hint(2) {finish=1 if global.xbox=1", 1),
    ("else {if room=rmTrainstationDownstairs {if global.xbox=1", "else {if room=rmTrainstationDownstairs and hm_hint(3) {finish=1 if global.xbox=1", 1),
    ("else {" + _AIM + "}}", "else {if hm_hint(0) {" + _AIM + "}}}", 1),
    ("if instance_exists(objKnockedOut) or instance_exists(objHoboKnockedOut) {if global.xbox=1",
     "if (instance_exists(objKnockedOut) or instance_exists(objHoboKnockedOut)) and hm_hint(1) {finish=1 if global.xbox=1", 1))

# напис у домах — та сама плашка, що в бою, але на місці одразу (ammoy=20); у rmOfficeEntrance — і коли гравця збив фургон
_HOUSE_PLATE = f"""if {NEW} {{
draw_set_valign(fa_center)
draw_set_halign(fa_center)
color2=merge_color(merge_color(c_aqua,c_fuchsia,0.5+lengthdir_x(0.5,dir*2.32)),c_white,0.5+lengthdir_x(0.5,dir*3))
color1=merge_color(c_maroon,merge_color(c_aqua,c_fuchsia,0.5-lengthdir_x(0.5,dir*2.32)),0.75+lengthdir_x(0.25,dir*3))
ammoy=20
draw_set_color(c_black)
draw_set_font(fntScore)
hm_anchor(-1,2)
draw_rectangle(0,view_hview[0]-ammoy-11,18+string_width(ammostring)+6,view_hview[0]-ammoy+11,0)
draw_set_color(color1)
draw_text_transformed(18+string_width(ammostring)*0.5+lengthdir_x(1,dir),view_hview[0]-ammoy+lengthdir_y(1,dir),ammostring,1,1,lengthdir_x(2,dir*1.34))
draw_set_color(color2)
draw_text_transformed(18+string_width(ammostring)*0.5+lengthdir_x(1,dir-180),view_hview[0]-ammoy+lengthdir_y(1,dir-180),ammostring,1,1,lengthdir_x(2,dir*1.34-10))
hm_anchor(0,0)
dir+=8
}} else {{
"""


def _house_plate(s, w):
    s = _swap(s, [
        ('if showammo=1 ammostring=string(objPlayer.ammo)+"/"', _PLATE_AMMO + 'if showammo=1 ammostring=string(objPlayer.ammo)+"/"', 1),
        ("or instance_exists(objECrawl) or", f"or (instance_exists(objECrawl) and {NEW}=0) or", 1),
        ("if instance_exists(objPlayerDead) {\n", f"if instance_exists(objPlayerDead) or ({NEW} and room=rmOfficeEntrance and instance_exists(objVan) and !instance_exists(objPlayer)) {{\n", 1),
        ('ammostring=global.restartkey+" TO RESTART!" \n',
         f'if {NEW} and global.xbox=1 ammostring="[START] TO RESTART" else ammostring=global.restartkey+" TO RESTART!"\n', 1),
        ("if showammo=1 {\n\n\ndraw_set_valign(fa_top)\n", "if showammo=1 {\n" + _HOUSE_PLATE + "draw_set_valign(fa_top)\n", 1)], w)
    return s.rstrip() + "\n}\n"


# --- куля влучає і під час добивання (порт 0x8a8490) -------------------------------------------------------------------------------------
# В exe подію «objEBullet» в objEnemyBash вимкнено першим рядком («exit»), а в добивань зброєю її немає зовсім: поки гравець добиває,
# кулі пролітають крізь нього. У порту вона жива в усіх цих об'єктів. Тіло — код exe після того «exit» зі змінами порту.
KILL_SCRIPT = "scrUpdKillShot"
KILLERS_OFF = ("objEnemyBash", "objEnemyHeadKick", "objPAttackThroat")   # подія є, але вимкнена
KILLERS_NEW = ("objPBluntKill", "objPAxeKill", "objPScissorKill", "objPSwordKill", "objPKnifeKill", "objPBrokenPoolKill", "objMCStompKill",
               "objMCChopKill", "objMCKnifeKill", "objPDrillKill", "objPSledgeKill", "objPMacheteKill", "objPBottleKill", "objPDartKill",
               "objPBoilingPotKill", "objPHammerKill")
_MC = "sprite_index=sprMCKillStomp or sprite_index=sprMCKillChop or sprite_index=sprMCKillCut"
_DEAD_SPR = "if bullets>1 my_id.sprite_index=sprPBackShotgun else my_id.sprite_index=sprPBackMachinegun\n"
_DEAD_MASK = "my_id=instance_create(x+lengthdir_x(24,edir),y+lengthdir_y(24,edir),objMaskDrop)\nmy_id.direction=edir-40+random(80)\nmy_id.speed=1.5+random(1)\n"
_DEAD_BODY = "if sprite_index=sprPAttackBashPolice {\nmy_id.sprite_index=sprPoliceGetUp\nmy_id.type=objPolice\n} else my_id.type=objEnemy\ninstance_destroy()"


def _kill_shot(dead):
    """Код події objEnemyBash після «exit» → скрипт: self — об'єкт добивання, other — куля."""
    if not dead.startswith("exit\nwith other {"):
        raise UpdatedError("накладка Updated: objEnemyBash, objEBullet — початок події інший")
    return "if !variable_local_exists(\"energie\") energie=0\nglobal.shake=10\n" + _swap(dead[len("exit\n"):].rstrip() + "\n", [
        (_DEAD_SPR, f"if {_MC} {{if bullets>1 my_id.sprite_index=sprMCBackShotgun else my_id.sprite_index=sprMCBackMachinegun}} else {{" + _DEAD_SPR.rstrip("\n") + "}\nmy_id.solid=0\n", 1),
        (_DEAD_MASK + "instance_destroy()\n}\n", f"""if {_MC} nothing=1 else {{
if object_index=objEnemyBash noweapon=1 else noweapon=0
if noweapon=0 {{
my_id=instance_create(x,y,objWeaponThrow)
my_id.direction=edir-25+random(50)
my_id.speed=2+random(1)
my_id.image_index=scrCurrentWeaponExt(sprite_index)
my_id.ammo=0
if image_index<0 with my_id instance_destroy()
}}
{_DEAD_MASK}}}
""", 1),
        (_DEAD_BODY, _DEAD_BODY.replace("sprite_index=sprPAttackBashPolice {", "sprite_index=sprPAttackBashPolice or sprite_index=sprPNightStickKill or sprite_index=sprPDrillKillPolice {") + "\n}", 1),
    ], "objEnemyBash, objEBullet")


def _kill_events(objects):
    """→ текст скрипта; події objEBullet усіх добивань кличуть його (зіткнення — номер об'єкта, як у решти)."""
    by = {o.get("name"): o for o in objects if o.get("name")}
    find = lambda o: [e for e in by[o]["events"] if e["name"].startswith("Collision:objEBullet(")]
    src = find("objEnemyBash")
    if len(src) != 1 or len(src[0]["actions"]) != 1:
        raise UpdatedError("накладка Updated: objEnemyBash — подія objEBullet")
    dead = src[0]["actions"][0]["args"][0].replace("\r\n", "\n")
    call = f"if {NEW} {KILL_SCRIPT}()\n"
    for name in KILLERS_OFF:
        e = find(name)
        if len(e) != 1 or not e[0]["actions"][0]["args"][0].lstrip().startswith("exit"):
            raise UpdatedError(f"накладка Updated: {name} — подія objEBullet не вимкнена")
        e[0]["actions"][0]["args"][0] = call
    for name in KILLERS_NEW:
        if find(name):
            raise UpdatedError(f"накладка Updated: {name} уже має подію objEBullet")
        by[name]["events"].append({**src[0], "actions": [{**src[0]["actions"][0], "args": [call]}]})
    return _kill_shot(dead)


# смерть від удару під час добивання: тіло ворога лишається і для дриля, а над поліцейським — поліцейський (порт 0x744b40)
_MELEE_BASH = "if sprite_index=sprPAttackBash {\nmy_id=instance_create(x,y,objKnockedOut)\nmy_id.angle=image_angle\nmy_id.type=objEnemy\n}\n"
_MELEE_BODY = _do((_MELEE_BASH, _MELEE_BASH.replace("sprPAttackBash {", f"sprPAttackBash or ({NEW} and sprite_index=sprPKillDrill) {{") + f"""if {NEW} {{
if sprite_index=sprPAttackBashPolice or sprite_index=sprPNightStickKill or sprite_index=sprPDrillKillPolice {{
my_id=instance_create(x,y,objKnockedOut)
my_id.sprite_index=sprPoliceGetUp
my_id.angle=image_angle
my_id.type=objPolice
}}
}}
""", 1))

# хто повзе: двері після проби повертаються такими, як були (в exe — відмикаються); objDoorH — нащадок objDoorV
_CRAWL_DOORS = _do(
    ("with objDoorH solid=1\nwith objDoorV solid=1\n", f"if {NEW} {{with objDoorV {{test=solid solid=1}}}} else {{\nwith objDoorH solid=1\nwith objDoorV solid=1\n}}\n", 1),
    ("with objDoorH solid=0\nwith objDoorV solid=0\n", f"if {NEW} {{with objDoorV solid=test}} else {{\nwith objDoorH solid=0\nwith objDoorV solid=0\n}}\n", 1))

# --- порядкова звірка порту з GML (2026-12-30, docs/UPDATED_PORT.md, «Порядкова звірка») -----------------------------------------------
# Погоня: alert=3 ставиться ДО пошуку шляху, тож ворог, до якого шляху немає (scrChase: alert=0), кидає погоню, а не стоїть у ній
def _chase(fn="scrChase", n=1):
    old = f"if alert=2 {{{fn}(path,objPlayer.x,objPlayer.y) alert=3}}"
    return _do((old, f"if alert=2 {{if {V22} {{alert=3 {fn}(path,objPlayer.x,objPlayer.y)}} else {{{fn}(path,objPlayer.x,objPlayer.y) alert=3}}}}", n))


# Під час погоні між ворогом і гравцем лише меблі чи скло (check=2): exe що 20 кадрів прокладає шлях до гравця наново; порт питає alert=2,
# чого в погоні не буває, — ворог добігає старим шляхом до кінця й аж тоді шукає знову (0x7844d0). У собак (0x784a00) різниця та сама, але
# до цього рядка не доходить жодна з двох ігор: scrDogStep ставить checkreload=20 просто перед викликом scrDogChaseSearch
_LOST = "if check=2 {scrChase(path,objPlayer.x,objPlayer.y) alert=3}"


# маска 20 (навпаки) — лише коли її вдягнено: 0x765fe0, 0x83aa50, 0x83d8e0
_MASK20 = _do(("if global.maskindex=20 {", f"if global.maskindex=20 and ({V22}=0 or global.maskon=1) {{", 1))
_BAG = "if sprite_index=sprPWalkUnarmed or sprite_index=sprPAttackPunch or sprite_index=sprPAttackBash noweapon=1 else noweapon=0\n"
# двері відчиняють і лікарі, і бос на мотоциклі; в exe вони йдуть крізь зачинені. Швидкість: (умова 1, 2) і решта — за кодом порту
_DOOR_OPEN = {
    "objDoorH": ("x>other.x and other.y<y", "x>other.x and other.y>y", "other.y<y+lengthdir_y(32,image_angle)", -7),
    "objDoorH2": ("x<other.x and other.y<y", "x<other.x and other.y>y", "other.y<y+lengthdir_y(32,image_angle)", 8),
    "objDoorV": ("y>other.y and other.x<x", "y>other.y and other.x>x", "other.x<x+lengthdir_x(32,image_angle+270)", 8),
    "objDoorV2": ("y>other.y and other.x<x", "y>other.y and other.x>x", "other.x<x+lengthdir_x(32,image_angle+270)", -8),
}


def _door_open(a, b, c, v):   # 0x4dd1a0, 0x4dfd90, 0x4e5c60, 0x4e8530
    return (f"if {V22}=0 or solid=1 exit\nswinger=2\nif abs(swingspeed)>3.5 exit\nif abs(swingspeed)<2 sound_play(sndDoorOpen)\n"
            f"if {a} {{swingspeed={v} exit}}\nif {b} {{swingspeed={-v} exit}}\nif {c} swingspeed={v} else swingspeed={-v}\n")


# кинута зброя збиває й безхатька (0x554d70)
_HOBO_THROWN = f"""if {V22}=0 exit
if instance_exists(objPlayer) {{
my_id=instance_create(x,y,objHoboKnockedOut)
my_id.direction=point_direction(objPlayer.x,objPlayer.y,x,y)
my_id.speed=2
my_id.image_angle=my_id.direction
if sprite_index=sprHoboWalkBat or sprite_index=sprHoboAttack {{
my_id=instance_create(x,y,objWeaponThrow)
my_id.image_index=4
my_id.direction=random(360)
my_id.ammo=0
my_id.speed=random(2)
}}
sound_play(sndDoorHit)
instance_destroy()
}}
"""


def _port_events(objects):
    """Події зіткнень, яких в exe немає зовсім."""
    by = {o.get("name"): o for o in objects if o.get("name")}
    like = next(e for e in by["objEnemy"]["events"] if e["name"].startswith("Collision:objBullet("))
    new = [(d, w, _door_open(*v)) for d, v in _DOOR_OPEN.items() for w in ("objBoss1", "objDoctorPatrol")]
    new += [("objHobo", "objWeaponThrow", _HOBO_THROWN)]
    new += [("objESubwayStatic", w, f"if {V22} hm_hit=1\n") for w in ("objBullet", "objWeaponThrow")]   # 0x565230
    for name, who, code in new:
        k = by[who]["index"]
        if any(e["type"] == like["type"] and e["number"] == k for e in by[name]["events"]):
            raise UpdatedError(f"накладка Updated: {name} уже має подію {who}")
        by[name]["events"].append({**like, "number": k, "name": f"Collision:{who}({k})", "actions": [{**like["actions"][0], "args": [code]}]})


# знепритомнілий безхатько, що опинився в стіні: ще три спроби вийти з неї (0x555b50)
_HOBO_WALL = "if !place_free(x,y) {move_outside_solid(direction-180,8) speed=0}\n"
_HOBO_TRY = "".join(f"if !place_free(x,y) {{x=hx y=hy move_outside_solid(direction{a},8)}}\n" for a in ("-90", "+90", "-180"))


def _calm(tail):   # працівники PhoneHom: гравець зник з очей — заспокоюються (0x55e810, 0x5571d0, 0x55a800)
    return _do((tail, tail + f" else {{if {V22} and alert=1 {{alert=0 alarm[0]=1}}}}", 1))


# Бонусні рівні HIGHBALL і EXPOSED (порт: 0x805aa0, 0x814240, 0x807cb0, 0x81c0a0): після них — екран очок, оцінка й рекорд зберігаються, далі
# меню; exe одразу повертає в меню. global.sequence порту для них — порожні номери кімнат 174 і 173, тут — самі кімнати рівнів. Два нові рядки
# оцінок і рекордів — наприкінці saves.dat, після puzzledone: старі збереження читаються як досі, а попередні збірки зайвого не бачать.
_BONUS = ("rmHighballer", "rmEurogamer")
_GRADES = _do(("repeat (20) {\nglobal.grade[i]=0\n", f"repeat (20+2*{V22}) {{\nglobal.grade[i]=0\n", 1),
              ("repeat (20) {\nglobal.highscore[i]=0\n", f"repeat (20+2*{V22}) {{\nglobal.highscore[i]=0\n", 1),
              ("global.puzzledone=real(file_text_read_string(file))\n", "global.puzzledone=real(file_text_read_string(file))\n"
               f"if {V22} {{\ni=20\nrepeat (2) {{\nfile_text_readln(file)\nif !file_text_eof(file) global.grade[i]=real(file_text_read_string(file))\n"
               "file_text_readln(file)\nif !file_text_eof(file) global.highscore[i]=real(file_text_read_string(file))\ni+=1\n}\n}\n", 1))
_GRADES_SAVE = _do(("file_text_write_string(file,string(global.puzzledone))\n", "file_text_write_string(file,string(global.puzzledone))\n"
                    f"if {V22} {{\ni=20\nrepeat (2) {{\nfile_text_writeln(file)\nfile_text_write_string(file,string(global.grade[i]))\n"
                    "file_text_writeln(file)\nfile_text_write_string(file,string(global.highscore[i]))\ni+=1\n}\n}\n", 1))


def _bonus_level(room):   # той самий рядок — у гілках «без вступу» і «зі вступом»
    old = f'global.sequence=rmChapter\nglobal.level={room}\n'
    return old, old + f"if {V22} global.sequence={room}\n", 2


SCRIPTS = {
    "scrCarNextRoom": _do(*((f"if argument0={r} {{nextroom=rmMenu", f"if argument0={r} and {V22}=0 {{nextroom=rmMenu", 1) for r in _BONUS)),
    "scrGetCurrentLevel": lambda s, w: "".join(f"if global.sequence={r} return {21 + k}\n" for k, r in enumerate(_BONUS)) + s,
    "scrGetSequence": lambda s, w: "if argument0=rmHighballer or argument0=rmEurogamer "
                                   "{global.sequence=rmMenu song=working_directory+\"\\HorseSteppin.mp3\" return global.sequence}\n" + s,
    "scrLoadUnlocked": _GRADES, "scrSaveUnlocked": _GRADES_SAVE,
    "scrMeleeChaseSearch": _do((_LOST, f"if {V22} {{if alert=2 {{alert=3 scrChase(path,objPlayer.x,objPlayer.y)}}}} else {{{_LOST}}}", 1)),
    "scrDogStep": _chase("scrDogChase"),
    "scrEFatStep": _chase(), "scrEMeleeStationaryStep": _chase(), "scrEMeleeStep": _chase(), "scrPInspectorStep": _chase(),
    "scrPoliceMeleeStationaryStep": _chase(n=2), "scrPoliceMeleeStep": _chase(n=2), "scrPolicePatrolStep": _chase(),   # друга — в коментарі
    # безхатько повертається на місце, лише якщо гравця не помітив щойно (0x77b5c0)
    "scrHoboStep": _chain(_chase(n=2), _do(("if point_distance(x,y,startx,starty)>4 scrReturn(path)\n}\nif !inst",
                                           f"if {V22}=0 or alert=0 {{if point_distance(x,y,startx,starty)>4 scrReturn(path)}}\n}}\nif !inst", 1))),
    # двоцівка ворога звучить як двоцівка гравця (0x78d050)
    "scrEnemyShoot": _do(("if sprite_index=sprEWalkDoubleBarrel {\nif reload>0 reload-=1 else {\nsound_play(sndShotgun)\n",
                          "if sprite_index=sprEWalkDoubleBarrel {\nif reload>0 reload-=1 else {\n"
                          f"if {V22} sound_play(sndDoubleBarrel) else sound_play(sndShotgun)\n", 1)),
    "scrPlayerMoveKeyboard": _MASK20, "scrXboxPlayerMove": _MASK20, "scrXboxPlayerShieldMove": _MASK20,
    # валізу не взяти посеред удару чи добивання (0x843930)
    "scrXboxBag": _do((_BAG, f"if {V22} {{if scrIsWalking(sprite_index)=0 exit}}\n" + _BAG, 1)),
    "scrDialogueGetAnswers": _do(("message=2\n", f"message=2\nif {V20} messages=2\n", 1)),   # D-103, нижче — біля _FINAL_STICK
    "scrPlayerDieMelee": _MELEE_BODY,
    # маска 6 у поліції — з палицею, а не з ножем (0x801820)
    "scrGetMaskPowers": _do(("if global.maskindex=6 {sprite_index=sprPWalkKnife ammo=0}",
                             f"if global.maskindex=6 {{sprite_index=sprPWalkKnife if {NEW} and room=rmPoliceHQFloor1 sprite_index=sprPWalkNightStick ammo=0}}", 1)),
    # ворог без зброї її й не кидає (0x725cc0): номер від'ємний
    "scrThroatEnemy": _do(("my_id.ammo=ammo\n}\n", f"my_id.ammo=ammo\nif {NEW} {{if my_id.image_index<0 with my_id instance_destroy()}}\n}}\n", 1)),
    # ніж Байкера з'являється біля нього, а не впритул до стіни; узята маска — пауза перед кидком (0x8318a0)
    "scrXboxBikerKnife": _do(("with my_id {\nmove_contact_solid(global.dir,12)\n}\n", f"if {NEW}=0 {{\nwith my_id {{\nmove_contact_solid(global.dir,12)\n}}\n}}\n", 1),
                             ("quit=1\n", f"if {NEW} reload=30\nquit=1\n", 1)),
    "scrScoreDrawStory": _chain(_do(('if showammo=1 {ammostring=string(objPlayer.ammo)+"/"', _PLATE_AMMO + 'if showammo=1 {ammostring=string(objPlayer.ammo)+"/"', 1)), _HINTS),
    "scrStoryDrawAmmo": _house_plate,
    "scrKillShield": _do(("if place_meeting(x,y,objPlayer) and global.test=0  {\nglobal.test=2\n",
                          "if place_meeting(x,y,objPlayer) and global.test=0  {\nhm_hint_did(1)\nglobal.test=2\n", 1)),
    "scrPlayerPickUp": _chain(_DANGER, _do(("objPlayer.ammo=ammo\n", "objPlayer.ammo=ammo\nhm_hint_did(2)\n", 1),
                                           ("if sprite_index=sprPWalkUnarmed exit\nswitch global.test {\n",
                                            "if sprite_index=sprPWalkUnarmed exit\nhm_hint_did(3)\nswitch global.test {\n", 1))),
    "scrPlayerPickUp2": _DANGER, "scrPickUp360": _DANGER,
    "scrGoGetWeapon": _get_weapon(1), "scrPoliceGetWeapon": _get_weapon(2),
    "scrEPatrolStep": _do(("angle=direction\nimage_speed=speed*0.1\nif sprite_index=sprEWalkUnarmed {\n",
                           "angle=direction\nimage_speed=speed*0.1\nif sprite_index=sprEWalkUnarmed {\n" + f"if {ON} {{\n{_BOUNCE}}}\n", 1)),
    "scrERandomStep": lambda s, w: f"if {ON} scrMoveSolidOn()\n" + s,
    "scrIdleGetEnemy": _do(("if sprite_index=sprEWalkShotgun ammo=6 else ammo=24\n", "if sprite_index=sprEWalkShotgun ammo=6 else ammo=24\n" + _AMMO10, 1)),
    "scrPlayerShoot": _shoot,
    "scrCurrentWeaponExt": _weapon_ext,
    "scrIsWalking": _do(("if argument0=sprPHumanShieldMP5 return true\n",
                         f"if argument0=sprPHumanShieldMP5 return true\nif {ON} and argument0=sprPHumanShieldScorpion return true\n", 1)),
    "scrXboxMaskMenuStart": _PICKED,
    "scrXboxEffectorStart": _do(("if instance_exists(objPlayer) nothing=1 else {", "nothing=0\n"
                                 f"if {ON} {{if instance_exists(objMCBike) {{if objMCBike.sprite_index=sprMCGetOnBike nothing=2}}}}\n"
                                 "if instance_exists(objPlayer) or nothing=2 nothing=1 else {", 1)),
}


def _shield_glass(player_step):
    """Постріл з-за живого щита б'є скло перед собою — той самий код, що в удару objPlayerMouse (його й беремо)."""
    a, b = player_step.index("lastx=x\nlasty=y\nglobal.spacex=lengthdir_x(12,dir)\n"), player_step.index("\nx+=lengthdir_x(12,dir)\n")
    body = player_step[a:b]
    if body.count("with objGlassPanel") != 2 or body.count("{") != body.count("}"):
        raise UpdatedError("накладка Updated: objPlayerMouse Step — блок скла інший")
    spr = ("Silencer", "Uzi", "Magnum", "Scorpion", "DoubleBarrel", "MP5")
    names = [f"sprPHumanShield{n}Shoot{k}" for n in spr for k in (("1", "2") if n == "DoubleBarrel" else ("",))]
    cond = " or ".join(f"sprite_index={n}" for n in names)
    return _do(("if sprite_index=sprShieldSnapUzi or ", f"if {ON} {{\nif {cond} {{\n{body}\nx=lastx\ny=lasty\n}}\n}}\nif sprite_index=sprShieldSnapUzi or ", 1))


_ARROW = "if objPlayer.sprite_index=sprPWalkCrowbar {\n"
_CROWBAR = _do((_ARROW, f"if objPlayer.sprite_index=sprPWalkCrowbar or ({ON} and objPlayer.sprite_index=sprPAttackCrowbar) {{\n", 1))
_THROWN = "my_id=instance_create(x,y,objWeaponThrow)\nmy_id.speed=2.5\nmy_id.direction=-45\nmy_id.image_index=17\nmy_id.ammo=0\n"
_BOSS4_BODY = """my_id=instance_create(x,y,objEmpty)
my_id.image_speed=0
my_id.image_angle=image_angle
my_id.image_index=image_index
my_id.sprite_index=sprite_index
instance_destroy()
exit
state=8
"""
_BOSS_KEEP = """if hm_upd_rest() {
hm_back=1
hm_keep=-1
if surface_exists(global.surf3) and surface_exists(global.surf2) {
with objBloodPool addToSurface(global.surf3,0)
hm_keep=scrSaveSurface()
}
}
"""

# після смерті підлогу спершу запікає objEffector (global.loaded), потім повертається знімок
_BOSS_BACK = """if hm_upd_rest() {
if hm_back=1 and global.loaded=0 {
hm_back=0
if hm_keep>=0 and surface_exists(global.surf3) {
surface_set_target(global.surf3)
draw_clear_alpha(make_color_hsv(0,0,2),0)
draw_sprite(hm_keep,0,0,0)
surface_alpha()
surface_reset_target()
}
}
}
"""

# DEVIATION(D-100): прохання автора 2026-12-22. У грі (і в порту: 0x5dd230, 0x5ce7e0) смуги діалогу звужуються, лише поки портрет
# висунуто більш ніж на 40; закритий у перші 16 кадрів діалог лишав їх на 17.5…27.5. Тепер — щойно діалог закрито; в інших випадках те саме
_BARS_CLOSE = _do(("if phonex>40 {\nif blackx>15 blackx-=2.5\n}\n", "if phonex>40 or hm_upd(18) {\nif blackx>15 blackx-=2.5\n}\n", 1))

# Пропуск розмови, сну й туторіалу утриманням × (30 кадрів), прохання автора 2026-12-29. У порту нова розмова починається з
# presstart=1 (0x5be99a), тож × , яким її відкрито, одразу рахується як утримання; сни (0x6170f0) і туторіал (0x619df0) мають той самий
# лічильник для кнопки 11, що в exe — лише для правої кнопки миші. Дії після 30 кадрів — ті самі рядки, що в події миші exe.


def _hold_skip(actions):
    return lambda s, w: f"if global.xbox=1 and {V20} {{\nif checkbutton(0,getid(11)) {{\nif skip<30 skip+=1 else {{\n{actions}exit\n}}\n}} else skip=0\n}}\n" + s


_SKIP_DREAM = _hold_skip("""if room=rmDream1 objEffector.nextroom=rmSequence1
if room=rmDream2 objEffector.nextroom=rmSequence5
if room=rmDream3 objEffector.nextroom=rmSequence9
objEffector.next=1
objEffector.fade=1
objEffector.newsong=1
objEffector.song=working_directory+"\\DeepCover.mp3"
on=0
""")
_SKIP_TUTORIAL = _hold_skip("""objEffector.fade=1
objEffector.nextroom=rmPart
objEffector.next=1
objEffector.newsong=0
global.nextlevel=rmDream1
global.sequence=rmSequence1
""")

# DEVIATION(D-103): зауваження автора 2026-12-29 («вибір неправильно дає діалоги»); exe і порт (0x6d62b0, 0x792290) мають ті самі вади. Фінальна
# розмова: у відповіді на «Who are you working for?» — «message=2» замість «messages=2», тож після «Who are you people?» (4 репліки) гра
# показувала ще й четверту чужу; а стік, досі нахилений угору від ходьби, у першому ж кроці перемикав вибір на нижнє запитання
_FINAL_STICK = lambda s, w: s.rstrip() + f"\nif global.xbox=1 and {V20} {{pressup=1 pressdown=1}}\n"

_ELEVATOR = "instance_number(objPlayerBikerHouse)=0 exit\n"
EVENTS = {
    ("objCEO", "Step"): _chain(_CLEAVER_LINE, _calm("if check=0 {\nalert=1\nspeed=0\n}")), ("objWorker", "Step"): _chain(_CLEAVER_LINE, _calm("if check=0 {\nalert=1\nspeed=0\n}")),
    ("objEmployee", "Step"): _chain(_CLEAVER_LINE, _calm("if check=0 or check=2{\nalert=1\nspeed=0\n}")),
    # пасажир у метро гине від кулі й кинутої зброї (0x562920); подія зіткнення — _port_events
    ("objESubwayStatic", "Create"): lambda s, w: s.rstrip() + f"\nif {V22} hm_hit=0\n",
    ("objESubwayStatic", "Step"): _do(("global.my_id=id\nglobal.test=0\n", f"global.my_id=id\nglobal.test=0\nif {V22} {{if hm_hit global.test=1}}\n", 1)),
    # собака, що застрягла в стіні, шукає місце за 8 пікселів, а не за 4 (0x544db0)
    ("objDogPatrol", "Step"): _do(("4+i/20", f"4+4*{V22}+i/20", 3)),
    # офіціант повертає перед стіною так само завчасно, як і вбік (0x6814f0)
    ("objWaiter", "Step"): _do(("if !place_free(x,y+vspeed) vspeed=-vspeed", f"if !place_free(x,y+vspeed*(1+3*{V22})) vspeed=-vspeed", 1)),
    # кухар помічає Байкера лише біля прилавка (0x6d36d0)
    ("objSushiGuy", "Step"): _do(("if objPlayer.x>456 and objPlayer.y>352 {",
                                 f"if objPlayer.x>456 and objPlayer.y>352 and ({V22}=0 or (objPlayer.x<544 and objPlayer.y<416)) {{", 1)),
    # гравець загинув — вороги, що блукають, не завмирають (0x527b80, 0x514700)
    ("objEnemy", "Step"): _do(("if !instance_exists(objPlayer) {alert=0 speed=0 exit}", f"if !instance_exists(objPlayer) {{alert=0 if {V22}=0 speed=0 exit}}", 1)),
    ("objPolice", "Step"): _do(("if !instance_exists(objPlayer) {alert=0 speed=0 exit}", f"if !instance_exists(objPlayer) {{alert=0 if {V22}=0 speed=0 exit}}", 1)),
    ("objHoboKnockedOut", "Step"): _do((_HOBO_WALL, f"if {V22} {{\nvar hx,hy;\nhx=x\nhy=y\n{_HOBO_WALL}{_HOBO_TRY}}} else {{\n{_HOBO_WALL}}}\n", 1)),
    # ліфт, коли гравця в кімнаті немає, — три стінки, а не суцільний блок (0x4f80eb). Лише в цій гілці: далі «гравець у кабіні» перевіряється
    # маскою підлоги. У 1.0 маска стінок стояла завжди, і жоден ліфт не рушав (test_exits.py)
    ("objElevator", "Step"): _do((_ELEVATOR, _ELEVATOR.replace("exit", f"{{if {V22} mask_index=sprElevatorMask exit}}"), 1)),
    # блювання: маска спадає на початку, а не наприкінці (0x6561c0)
    ("objPVomit", "Step"): _chain(lambda s, w: f"if {V22} {{if image_index>2 and global.maskon=1 global.maskon=0}}\n" + s,
                                  _do(("global.maskon=0\nmy_id.maskon=0\n", f"if {V22}=0 global.maskon=0\nmy_id.maskon=0\n", 1))),
    # Байкер підводиться від Джонатана на 8 пікселів, а не на 11 (0x6e8d70)
    ("objBikerKillJonatan", "Step"): _do(("(11,image_angle-180)", f"(11-3*{V22},image_angle-180)", 2)),
    # вибір глави (0x603a30): подробиці — й для бонусних рівнів; лікарня й зі вступом починається з титулу глави; ASSAULT зі вступом — TurfIntro
    ("objLevelSelect", "Mouse:GlobalLeftPressed"): _do(
        ("if state=0 and select<20 {state=1 exit}", f"if state=0 and (select<20 or {V22}) {{state=1 exit}}", 1),
        *map(_bonus_level, _BONUS),
        ("global.level=rmHospitalCutscene\n", f"if {V22} global.level=rmHospitalTitle else global.level=rmHospitalCutscene\n", 1),
        ('global.level=rmSequence13Downstairs\nglobal.pretitle="THIRTEENTH CHAPTER"\nglobal.title="ASSAULT"\nsong=working_directory+"\\DeepCover.mp3"\n',
         'global.level=rmSequence13Downstairs\nglobal.pretitle="THIRTEENTH CHAPTER"\nglobal.title="ASSAULT"\nsong=working_directory+"\\DeepCover.mp3"\n'
         f'if {V22} song=working_directory+"\\TurfIntro.mp3"\n', 1)),
    ("objPhoneConversation", "Create"): lambda s, w: s.rstrip() + f"\nif global.xbox=1 and {V20} presstart=1\n",
    ("objFinalDialogue", "Create"): _FINAL_STICK,
    ("objLightingEngine", "Step"): _SKIP_DREAM, ("objTutorialLight", "Step"): _SKIP_TUTORIAL,
    ("objEffectorHouse", "Draw"): _BARS_CLOSE, ("objDizzy", "Draw"): _BARS_CLOSE,   # objDizzy — лікарня: малює смуги за objEffectorHospital
    **{(o, "Collision:objEnemy(6)"): _door("if sprite_index=sprEWalkM16 ammo=24\n") for o in ("objDoorH", "objCellDoor")},
    **{(o, "Collision:objEnemy(6)"): _door("if sprite_index=sprEWalkShotgun ammo=6 else ammo=24\n") for o in ("objDoorH2", "objDoorV", "objDoorV2")},
    ("objWeaponThrow", "Step"): _chain(_BODY, _score_once(THROW)),
    ("objThrowingWeapon", "Step"): _chain(_BODY, _score_once(THROW), _do((
        "if sprite_index=sprEWalkUnarmed nothing=1 else {\nmy_id=instance_create(x,y-12,objScore)\n",
        f"if sprite_index=sprEWalkUnarmed nothing=1 else if hm_first(id,{BALL}) {{\nmy_id=instance_create(x,y-12,objScore)\n", 1))),
    ("objPlayerMouse", "Step"): _chain(_BODY, _score_once(PUNCH), _do(("if aimfar {\n", "if aimfar {\nhm_hint_did(0)\n", 1))),
    ("objPlayerMouseHouse", "Step"): _BODY,
    ("objPigButcher", "Step"): _BODY,
    ("objKnockedOut", "AnimationEnd"): _do(
        ("if type=objEnemyIdleSmoke type=objEnemy\n", f"if type=objEnemyIdleSmoke type=objEnemy\nif {ON} and type=objEnemySit type=objEnemy\n", 1),
        ("my_id=instance_create(x,y,type)\n", "my_id=instance_create(x,y,type)\nhm_flags_copy(id,my_id)\n", 1)),
    # смерть боса: тіло лишається об'єктом ще на крок (стан 8), приціл відпускається, рівень завершується після зникнення кулі;
    # image_speed=0 — з exe (рядок 297): порт його тут не пише, і тіло прокручувало б самогубство без кінця
    ("objBoss4", "Step"): _do(
        ("if !instance_exists(objPlayer) {\nsprite_index=sprBoss4Idle", f"""if {ON} and state=8 {{
my_id=instance_create(x,y,objEmpty)
my_id.sprite_index=sprBoss4Die
my_id.image_index=19
if hm_rec(17) my_id.image_speed=0
instance_destroy()
exit
}}
if !instance_exists(objPlayer) {{
sprite_index=sprBoss4Idle""", 1),
        # DEVIATION(D-45): 61 крок по 0.2 у double — 12.199999999999989, мінус 0.2 — менше 12, і постріл є; у float різниця менша за допуск
        # порівняння, тож «< 12» не справджувалось ніколи: ні кулі, ні звуку. «<= 12» спрацьовує рівно раз, на тому самому 61-му кроці
        ("if image_index>12 and image_index-0.2<12 {\n", "if image_index>12 and (image_index-0.2<12 or (hm_rec(17) and image_index-0.2<=12)) {\n", 1),
        (_BOSS4_BODY, f"if {ON} {{\nimage_index=19\nsprite_index=sprBoss4Die\nstate=8\nglobal.enemy=-1234\nexit\n}}\n" + _BOSS4_BODY, 1),
        ("with objPlayer energie=100\ninstance_create(x,y,objLevelComplete)\nsound_play(sndMagnum)\n}\n",
         f"with objPlayer energie=100\nif {ON}=0 instance_create(x,y,objLevelComplete)\nsound_play(sndMagnum)\n}}\n"
         f"if {ON} and image_index>12 {{\nif !instance_exists(objEBullet) and instance_exists(objPlayer) and !instance_exists(objLevelComplete) "
         "instance_create(x,y,objLevelComplete)\n}\n", 1)),
    # маска 10
    ("objEnemy", "RoomStart"): _do(("if global.maskindex=10 ammo=ceil(ammo*1.33)", f"if {ON}=0 and global.maskindex=10 ammo=ceil(ammo*1.33)", 1)),
    ("objEffector", "RoomStart"): _do(("if !instance_exists(objMaskMenu) {if global.maskindex=14 bamount=1}\n",
                                       "if !instance_exists(objMaskMenu) {if global.maskindex=14 bamount=1}\nif !instance_exists(objMaskMenu) {\n" + _ammo() + "}\n", 1)),
    ("objEffector", "Step"): _do(("scrLoadMask()\nglobal.maskload=0\n", "scrLoadMask()\n" + _ammo() + "global.maskload=0\n", 1)),
    ("objMaskMenu", "KeyPress:vk_enter"): _PICKED,
    ("objECrawl", "Step"): _CRAWL_DOORS, ("objBodyguardCrawl", "Step"): _CRAWL_DOORS,
    # лікарня: після відновлення запаморочення починається з нуля (0x5e5c20)
    ("objEffectorHospital", "Step"): lambda s, w: s.rstrip() + f"\nif {NEW} {{if global.loaded=1 {{objDizzy.dizziness=0 global.loaded=0}}}}\n",
    # каналізація: лом у руках — теж після удару; кидається лише тоді, коли він є
    ("objSecretSewer", "Draw"): _CROWBAR,
    ("objSecretSewer", "RoomStart"): _do(("if !instance_exists(objPlayer) {\ninstance_create(580,528,objPlayerMouse)\n}", _gate(
        "if !instance_exists(objPlayer) {\ninstance_create(580,528,objPlayerMouse)\n}\n",
        "if !instance_exists(objPlayer) and !instance_exists(objPlayerDead) instance_create(590,528,objPlayerMouse)\n")[1], 1)),
    ("objPlayerClimbDown", "Create"): lambda s, w: _do((_THROWN, _gate(
        _THROWN, "with objPlayerMouse {\nif sprite_index=sprPWalkCrowbar or sprite_index=sprPAttackCrowbar {\n" + _THROWN + "}\n}\n")[1], 1))(s.rstrip("\n") + "\n", w),
    ("objPlayerClimbDown", "RoomEnd"): lambda s, w: f"if {ON} {{with objSecretSewer enter=0}}\n" + s,
    ("objPlayerMouseHouse", "RoomStart"): lambda s, w: s.rstrip("\n") + (
        f"\nif {ON} {{\nif room=rmSecretSewer {{\nmaskon=1\nmaskindex=global.maskindex\nglobal.maskon=1\n}}\n}}\n"),
    ("objPlayerMouseHouse", "Create"): lambda s, w: f"if {ON} {{with objPlayerMouse scrPlayerAnimationEnd()}}\n" + s,
    # байкер
    ("objPlayerBikerKick", "Step"): _do(("global.done=1 instance_create(x,y,objLevelComplete)",
                                         f"global.done=1 if {ON} instance_create(x,y,objGoToCar) instance_create(x,y,objLevelComplete)", 1)),
    ("objBikerSushi", "Step"): _do(("instance_create(x,y,objLevelComplete)\n", f"""instance_create(x,y,objLevelComplete)
if {ON} {{
with objEffectorHouse instance_destroy()
if !instance_exists(objEffector) {{
my_id=instance_create(x,y,objEffector)
my_id.leveltitle=""
my_id.blackx=0
my_id.amount=180
}}
}}
""", 1)),
    # двобій із Байкером: кров, що була на підлозі до нього, повертається після смерті
    ("objPlayerBoss", "Create"): _do(
        ("global.loaded=1\ngame_save(", "global.loaded=1\n" + _BOSS_KEEP + "game_save(", 1),
        ("global.loaded=0\n", f"global.loaded=0\nif {ON} hm_back=0\n", 1)),   # 1 — лише в збереженні
    ("objPlayerBoss", "Step"): _do(
        ("if global.xbox=1 scrXboxRestartDead()\n", _BOSS_BACK + "if global.xbox=1 scrXboxRestartDead()\n", 1),
        ("if global.test>0 {\n", f"if global.test>0 {{\nif {ON} {{if hm_keep>=0 sprite_delete(hm_keep)}}\n", 1)),
    ("objPolice", "RoomStart"): lambda s, w: s.rstrip() + "\n" + _AMMO10,
}


def apply(script_src: dict, objects: list) -> list:
    """→ імена нових скриптів"""
    step = next(a["args"][0] for o in objects if o.get("name") == "objPlayerMouse" for e in o["events"] if e["name"] == "Step"
                for a in e["actions"] if a["kind"] == 7).replace("\r\n", "\n")
    events = dict(EVENTS)
    events["objPlayerShieldMouse", "Step"] = _shield_glass(step)
    _apply_scripts(script_src, SCRIPTS)
    _apply_events(objects, events)
    script_src[KILL_SCRIPT] = _kill_events(objects)
    _port_events(objects)
    return [KILL_SCRIPT]
