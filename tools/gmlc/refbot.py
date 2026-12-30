"""Бот для звірки з еталоном: грає в tools/gmlc/refgm.py, бачачи стан рушія, і видає ввід геймпада (рядок на кадр).

Шукає зброю, йде до ворогів по вільних комірках, цілиться, стреляє / б'є, добиває, бере живий щит, кидає порожню зброю, ходить
між поверхами; з hunt=True знає ще й бої з босами (тактика — з коду їхніх об'єктів). Мета — виконати якомога більше коду гри, а не грати добре. Випадковість — власна (random.Random(seed)): той самий
seed дає той самий ввід.
"""

import math
import random
import re
from collections import deque

A, B, X, Y, START, BACK, LB, RB, RSTICK = 0x1000, 0x2000, 0x4000, 0x8000, 0x10, 0x20, 0x100, 0x200, 0x80
SHIELD = ("Magnum", "DoubleBarrel", "Scorpion", "Uzi", "MP5", "Silencer")   # з цією зброєю й патронами A бере живий щит
GUNS = ("M16", "Shotgun", "Magnum", "DoubleBarrel", "Scorpion", "Uzi", "MP5", "Silencer", "Kalashnikov", "Bossgun", "Nailgun")
CELL = 16
WALK = ("objWallSoftH", "objWallSoftV", "objGlassPanelH", "objGlassPanelV", "objGlassPanelHBroken", "objGlassPanelVBroken")   # тверді лише під час ходьби (scrMoveSolidOn)


class Bot:
    def __init__(self, eng, seed, pause=0.0005, hunt=False):
        self.e, self.r, self.pause, self.hunt = eng, random.Random(seed), 0 if hunt else pause, hunt
        self.n = {o["name"]: i for i, o in reversed(eng.objects.items())}
        self.spr = {i: s["name"] for i, s in eng.sprites.items()}
        self.room, self.grid, self.grid_at = None, None, -999
        self.goal, self.goal_until = None, 0
        self.path, self.path_at = None, -999
        self.last, self.stuck = (0, 0), 0
        self.regrab, self.bad = 0, {}

    def all(self, *names):
        return [i for n in names for i in self.e.fam.get(self.n.get(n, -1), ()) if not i.dead]

    def entry(self, room):
        """де й ким гравець входить у кімнату в грі: ліфт чи прохід іншої кімнати з nextroom сюди (movex, movey) → (об'єкт, x, y);
        None — кімната має свого гравця або переходу з координатами немає"""
        e = self.e
        if any(self.n["objPlayer"] in e.parents[d["object"]] for d in e.room_info(room)["instances"]):
            return None
        for k in e.room_files:
            q, at = e.room_info(k), e.room_order.index(k) if k in e.room_order else None
            for d in q["instances"]:
                c = dict(re.findall(r"\b(nextroom|movex|movey) *= *([^\n;]+)", d["creation_code"]))
                to = c.get("nextroom", "").strip()
                if at is not None and to in ("room_next(room)", "room_previous(room)"):
                    n = at + (1 if to == "room_next(room)" else -1)
                    to = e.room_names[e.room_order[n]] if 0 <= n < len(e.room_order) else ""
                if to == e.room_names[room] and k != room and "movex" in c:
                    who = "objPlayerBiker" if any(i["object"] == self.n["objPlayerBiker"] for i in q["instances"]) else "objPlayerMouse"
                    return self.n[who], int(d["x"] + float(c["movex"])), int(d["y"] + float(c["movey"]))
        return None

    def arrive(self):
        """після штучного переходу: гравець, якщо його в кімнаті немає (поверх, куди в грі їдуть ліфтом), і зброя поруч"""
        e, r, out = self.e, self.r, []
        if not self.all("objSolid") or self.all("objMaskMenu"):
            return out
        ps = self.all("objPlayer")
        self.cells(None)
        self.grid_at, self.room = e.frame, e.room
        w, h, busy = self.grid
        if ps:
            x, y = int(ps[0].x), int(ps[0].y)
        else:
            exits = self.all("objElevator", "objTransitioner", "objTeleporter", "objHospitalElevator")
            foes = self.all("objEnemy")
            spots = [(a * CELL + 8, b * CELL + 8) for a in range(1, w - 2) for b in range(1, h - 2) if (a, b) not in busy]
            if exits:
                t = r.choice(exits)
                x, y = min(spots, key=lambda q: math.hypot(q[0] - t.x, q[1] - t.y))
            else:
                x, y = max(r.sample(spots, min(12, len(spots))), key=lambda q: min([math.hypot(q[0] - f.x, q[1] - f.y) for f in foes] or [0]))
            out.append((self.n["objPlayerMouse"], x, y))
        if self.hunt and any(self.n["objPlayer"] in e.parents[d["object"]] for d in e.room_info(e.room)["instances"]):
            return out   # рівень починається тут: зброя — лише та, що в кімнаті
        a, b = x // CELL, y // CELL
        near = [(i, j) for i in range(a - 3, a + 4) for j in range(b - 3, b + 4) if (i, j) not in busy and 0 <= i < w and 0 <= j < h]
        out += [(self.n["objWeapon"], i * CELL + 8, j * CELL + 8) for i, j in r.sample(near, min(3, len(near)))]
        return out

    def cells(self, p):
        """вільні комірки: маска гравця 16 × 16 не торкається твердого"""
        e = self.e
        boxes = [e.bbox(i) for i in self.all("objSolid")]
        w, h = e.width // CELL + 1, e.height // CELL + 1
        busy = set()
        for L, T, R, B in boxes:
            for x in range(max(0, (L - 6) // CELL), min(w - 1, (R + 6) // CELL) + 1):
                for y in range(max(0, (T - 6) // CELL), min(h - 1, (B + 6) // CELL) + 1):
                    cx, cy = x * CELL + 8, y * CELL + 8
                    if L < cx + 7 and R > cx - 7 and T < cy + 7 and B > cy - 7:
                        busy.add((x, y))
        self.grid, self.ok, self.hard = (w, h, busy), {}, [i for i in e.main if i.solid and not i.dead] + self.all(*WALK)

    def fits(self, p, x, y):
        """чи поміститься гравець у цій точці — питає сам еталон (маска, а не наближення комірками)"""
        if (x, y) not in self.ok:
            e = self.e
            self.ok[x, y] = e.at(p, x, y, lambda: not any(e.coll(j, p) for j in self.hard))
        return self.ok[x, y]

    def route(self, p, tx, ty):
        w, h, busy = self.grid
        a, b = (int(p.x) // CELL, int(p.y) // CELL), (int(tx) // CELL, int(ty) // CELL)
        prev, q = {a: None}, deque([a])
        best, bd = a, 1e9 if self.hunt else abs(a[0] - b[0]) + abs(a[1] - b[1])
        while q:
            c = q.popleft()
            d = math.hypot(c[0] * CELL + 8 - tx, c[1] * CELL + 8 - ty) if self.hunt else abs(c[0] - b[0]) + abs(c[1] - b[1])
            if d < bd:
                best, bd = c, d
            if c == b:
                break
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                n = c[0] + dx, c[1] + dy
                if not (0 <= n[0] < w and 0 <= n[1] < h) or n in prev:
                    continue
                if self.hunt:
                    x, y = n[0] * CELL + 8, n[1] * CELL + 8
                    free = self.fits(p, x, y) and self.fits(p, x - dx * CELL // 2, y - dy * CELL // 2)
                else:
                    free = n not in busy
                if free:
                    prev[n] = c
                    q.append(n)
        out = []
        while best is not None:
            out.append(best)
            best = prev[best]
        return out[::-1]

    def steer(self, pad, p, tx, ty):
        """вийти точно в точку: гравець гальмує по 0.5 за кадр (scrXboxPlayerMove), тож відпускати треба раніше"""
        turn = -1 if self.e.G.get("maskindex") == 20 else 1   # ця маска міняє керування місцями
        for axis, at, to, v in (("lx", p.x, tx, p.u.get("myxspeed") or 0), ("ly", p.y, ty, p.u.get("myyspeed") or 0)):
            stop = at + (abs(v) * (abs(v) + 0.5)) * (1 if v > 0 else -1)
            if abs(to - stop) > 1.5:
                go = 32767 if to > stop else -32767
                pad[axis] = turn * (go if axis == "lx" else -go)

    def follow(self, pad, p, tx, ty):
        """hunt: по шляху — спершу стати на вісь руху, потім уздовж неї до повороту; False — ціль недосяжна"""
        f, me = self.e.frame, (int(p.x) // CELL, int(p.y) // CELL)
        at = lambda c: (c[0] * CELL + 8, c[1] * CELL + 8)   # noqa: E731
        if f - self.grid_at > 240 or self.room != self.e.room:
            self.cells(p)
            self.grid_at, self.room, self.path_at = f, self.e.room, -999
        if not self.fits(p, *at(me)):   # центр своєї комірки зайнятий — спершу до найближчого вільного
            near = [at((me[0] + i, me[1] + j)) for i in (-1, 0, 1) for j in (-1, 0, 1)]
            near = [q for q in near if self.fits(p, *q)]
            if near:
                self.steer(pad, p, *min(near, key=lambda q: math.hypot(q[0] - p.x, q[1] - p.y)))
                return True
        if f - self.path_at > 24 or me not in self.path:
            self.path, self.path_at = self.route(p, tx, ty), f
        k = self.path.index(me)
        end = at(self.path[-1])
        out = not (0 <= tx < self.e.width and 0 <= ty < self.e.height)   # машина стоїть за краєм кімнати
        if math.hypot(end[0] - tx, end[1] - ty) > 48 and k == len(self.path) - 1 and not out:
            return False
        if k == len(self.path) - 1:
            self.steer(pad, p, tx, ty)
            return True
        dx, dy = self.path[k + 1][0] - me[0], self.path[k + 1][1] - me[1]
        n = k + 1
        while n + 1 < len(self.path) and self.path[n + 1] == (self.path[n][0] + dx, self.path[n][1] + dy):
            n += 1
        c, x, y = at(me), *at(self.path[n])
        if dx and abs(p.y - c[1]) > 2 and not self.fits(p, p.x + dx * 6, p.y):
            x = p.x
        elif dy and abs(p.x - c[0]) > 2 and not self.fits(p, p.x, p.y + dy * 6):
            y = p.y
        self.steer(pad, p, x if dx or x == p.x else c[0], y if dy or y == p.y else c[1])
        return True

    def walk(self, pad, p, tx, ty):
        f = self.e.frame
        if self.hunt:
            if not self.follow(pad, p, tx, ty) and self.goal is not None:
                self.bad[self.goal.id] = f + 3000
                self.goal = None
            self.stuck = self.stuck + 1 if (p.x, p.y) == self.last else 0
            self.last = (p.x, p.y)
            if self.stuck > 40:
                pad["lx"], pad["ly"] = self.r.choice((-32767, 0, 32767)), self.r.choice((-32767, 0, 32767))
                if self.stuck > 60:
                    self.stuck, self.goal, self.path_at = 0, None, -999
            return
        if f - self.grid_at > 240 or self.room != self.e.room:
            self.cells(p)
            self.grid_at, self.room = f, self.e.room
            self.path_at = -999
        if f - self.path_at > 12:
            self.path, self.path_at = self.route(p, tx, ty), f
        x, y = tx, ty
        me = (int(p.x) // CELL, int(p.y) // CELL)
        if me in self.path:
            k = self.path.index(me) + 1
            if k < len(self.path):
                x, y = self.path[k][0] * CELL + 8, self.path[k][1] * CELL + 8
        dx, dy = x - p.x, y - p.y
        if abs(dx) > 2:
            pad["lx"] = 32767 if dx > 0 else -32767
        if abs(dy) > 2:
            pad["ly"] = -32767 if dy > 0 else 32767
        self.stuck = self.stuck + 1 if (p.x, p.y) == self.last else 0
        self.last = (p.x, p.y)
        if self.stuck > 40:   # застряг: випадковий крок і нова мета
            pad["lx"], pad["ly"] = self.r.choice((-32767, 0, 32767)), self.r.choice((-32767, 0, 32767))
            if self.stuck > 70:
                self.stuck, self.goal = 0, None

    def aim(self, pad, p, t, spread=0.05):
        a = math.atan2(t.y - p.y, t.x - p.x) + self.r.uniform(-spread, spread)
        pad["rx"], pad["ry"] = int(math.cos(a) * 32767), int(-math.sin(a) * 32767)

    def forget(self, seed):
        """після відмотування: інстанси вже інші, а грати треба інакше"""
        self.r = random.Random(seed)
        self.goal, self.path, self.path_at, self.grid_at, self.stuck, self.regrab = None, None, -999, -999, 0, 0

    def boss(self, pad, p, look):
        """бої з босами → True, якщо кадр уже вирішено"""
        r, f = self.r, self.e.frame
        one = lambda *n: next(iter(self.all(*n)), None)   # noqa: E731
        dist = lambda i: math.hypot(i.x - p.x, i.y - p.y)   # noqa: E731
        var = lambda i, n: i.u.get(n) or 0   # noqa: E731
        tap = f % 8 < 3
        armed = "Unarmed" not in look and "Punch" not in look
        kind = self.e.objects[int(p.object_index)]["name"]

        def sees(i):
            return not any(self.e.on_line(s, p.x, p.y, i.x, i.y) for s in self.all("objSolid"))

        def away(i, turn=0.0):
            a = math.atan2(p.y - i.y, p.x - i.x) + turn
            pad["lx"], pad["ly"] = int(math.cos(a) * 32767), int(-math.sin(a) * 32767)

        def evade(x, y, v=3.0):
            """втекти від точки: напрямок, де за 24 кадри гравець найдалі від неї й ні в що не впирається"""
            best, bs = 0.0, -1e9
            for k in range(16):
                a, n, s = k * math.pi / 8, 0, 0.0
                while n < 24:
                    qx, qy = p.x + math.cos(a) * v * (n + 4), p.y + math.sin(a) * v * (n + 4)
                    if not self.fits(p, round(qx / 6) * 6, round(qy / 6) * 6):
                        break
                    n += 4
                    s = math.hypot(qx - x, qy - y)
                s = n * v + s + r.uniform(0, 30)
                if s > bs:
                    best, bs = a, s
            pad["lx"], pad["ly"] = int(math.cos(best) * 32767), int(-math.sin(best) * 32767)

        def fetch(items):
            t = min(items, key=dist, default=None)
            if t is None:
                return False
            self.walk(pad, p, t.x, t.y)
            if dist(t) < 34:
                self.aim(pad, p, t, 0.0)
            pad["lt"] = 255 if dist(t) < 34 and f % 6 < 3 else 0
            return True

        if not kind.startswith("objPlayer"):   # добивання
            pad["rt"] = 255 if tap else 0
            return True
        house = kind.endswith("House")
        lying = [i for i in self.all("objSpecificWeapon", "objWeapon") if i.speed == 0]

        hall = one("objBoss4", "objBossPhone")
        if hall:
            phone, gun, crawl = one("objBossPhone"), one("objBossgun"), one("objBodyguardCrawl")
            guard = one("objBodyguard")
            down = guard is not None and "KnockedOut" in self.spr.get(int(guard.sprite_index), "")
            state = var(hall, "state") if one("objBoss4") else 9
            if state == 0:
                self.walk(pad, p, 244, 300)
            elif state in (1, 2):
                cats = [i for i in self.all("objPanther") if var(i, "state") >= 1]
                if "Trophy" not in look:
                    fetch([i for i in lying if int(i.image_index) == 20])
                elif cats and "Sit" in self.spr.get(int(min(cats, key=dist).sprite_index), ""):   # не бачить гравця — вийти до неї
                    cat = min(cats, key=dist)
                    self.walk(pad, p, cat.x, cat.y)
                    self.aim(pad, p, cat, 0.02)
                elif cats:
                    cat = min(cats, key=dist)
                    self.aim(pad, p, cat, 0.02)
                    pad["rt"] = 255 if dist(cat) < 34 + r.random() * 16 and tap else 0
                    if var(cat, "state") == 3:
                        away(cat, r.uniform(-1, 1))
            elif state == 3 and crawl:
                self.walk(pad, p, crawl.x, crawl.y)
            elif state == 3 and guard and down:
                self.walk(pad, p, guard.x, guard.y)
            elif state == 3 and guard and var(guard, "state") == 3:
                self.aim(pad, p, guard, 0.02)
                if armed:
                    pad["lt"] = 255 if dist(guard) < 170 and sees(guard) and f % 4 < 2 else 0
                    if not sees(guard):
                        self.walk(pad, p, guard.x, guard.y)
                else:
                    fetch(lying)
            elif state == 4 and not house:
                him = self.spr.get(int(hall.sprite_index), "")
                knives = [i for i in lying if int(i.image_index) >= 27]
                if not armed:
                    if not fetch(knives):
                        away(hall, r.uniform(-1, 1))
                else:
                    self.aim(pad, p, hall, 0.02)
                    if not sees(hall) or dist(hall) > 150:
                        self.walk(pad, p, hall.x, hall.y + 60)
                    elif "Shoot" in him or "Reload" in him:
                        pad["lt"] = 255 if f % 4 < 2 else 0
            elif state == 9:
                if phone and var(phone, "on") == 1 and var(phone, "talked") == 0:
                    self.walk(pad, p, phone.x, phone.y)
                    self.aim(pad, p, phone, 0.0)
                    pad["rt"] = 255 if tap else 0
                elif gun and phone and var(phone, "talked") == 1:
                    self.walk(pad, p, gun.x, gun.y)
                    pad["lt"] = 255 if dist(gun) < 16 and tap else 0
                else:
                    self.walk(pad, p, *((112, 48) if "Bossgun" in look else (244, 260)))
            return True

        old = one("objOldman")
        if old:
            if var(old, "state") == 0:
                self.walk(pad, p, 240, 180)
            return True

        bag, biker, pry, crawl = one("objGolfBag"), one("objBoss2"), one("objBoss2Pry", "objBoss2GetUp"), one("objBoss2Crawl")
        if biker or pry or crawl:
            if "Club" not in look and bag and bag.image_index == 0:
                self.walk(pad, p, bag.x, bag.y)
                pad["lt"] = 255 if dist(bag) < 24 and tap else 0
            elif crawl:
                self.walk(pad, p, crawl.x, crawl.y)
            elif pry:
                self.aim(pad, p, pry, 0.02)
                if one("objBoss2Pry"):
                    if dist(pry) > 22:
                        self.walk(pad, p, pry.x, pry.y)
                    pad["rt"] = 255 if dist(pry) < 34 and tap else 0
            elif var(biker, "state") == 0:
                self.walk(pad, p, biker.x, biker.y - 60)
            else:
                self.aim(pad, p, biker, 0.3)
                knife = one("objCleaver")
                if self.room != self.e.room or f - self.grid_at > 240:
                    self.cells(p)
                    self.grid_at, self.room, self.path_at = f, self.e.room, -999
                if knife and knife.speed == 0:   # застряг у стіні: байкер піде витягати — чекати поруч
                    if dist(knife) > 44:
                        self.walk(pad, p, knife.x, knife.y)
                elif knife:
                    evade(knife.x, knife.y)
                elif dist(biker) < 110 or var(biker, "attack") == 1:
                    evade(biker.x, biker.y)
            return True

        ceo = one("objCEO")
        if ceo and "Biker" in kind:
            self.aim(pad, p, ceo, 0.02)
            if dist(ceo) > 18 and not one("objPhoneConversation"):
                self.walk(pad, p, ceo.x, ceo.y)
            pad["rt"] = 255 if var(ceo, "talked") == 2 and dist(ceo) < 40 and tap else 0
            return True

        dump, hobo, flat = one("objDumpster"), one("objHobo"), one("objHoboKnockedOut")
        if hobo or flat:
            if flat:
                self.walk(pad, p, flat.x, flat.y)
                pad["buttons"] |= 0x1000 if dist(flat) < 26 and tap else 0
            elif not house:
                self.aim(pad, p, hobo, 0.02)
                if dist(hobo) > 26:
                    self.walk(pad, p, hobo.x, hobo.y)
                pad["rt"] = 255 if dist(hobo) < 34 and tap else 0
            return True
        if dump and var(dump, "on") == 0:
            self.walk(pad, p, dump.x + 20, dump.y + 20)
            self.aim(pad, p, dump, 0.0)
            pad["rt"] = 255 if dist(dump) < 60 and tap else 0
            return True

        dog, beg, sit = one("objBoss1"), one("objBoss1Down"), one("objBoss3Kneel")
        if beg:   # добивання — лише коли вже не підведеться; інакше чекати осторонь
            if beg.image_index == 1 or var(beg, "dead") or "Beg" in self.spr.get(int(beg.sprite_index), ""):
                self.walk(pad, p, beg.x, beg.y)
            elif dist(beg) < 100:
                evade(beg.x, beg.y)
            return True
        if dog and not house:
            loud = [i for i in lying if int(i.image_index) in (1, 6) and var(i, "ammo") > 0]
            if not (("Shotgun" in look or "DoubleBarrel" in look) and var(p, "ammo") > 0):
                fetch(loud) or away(dog, r.uniform(-1, 1))
            else:
                self.aim(pad, p, dog, 0.02)
                pad["rt"] = 255 if dist(dog) < 110 and sees(dog) and tap else 0
                if dist(dog) < 60:
                    away(dog, r.uniform(-1, 1))
            return True
        if sit:
            self.walk(pad, p, sit.x, sit.y)
            return True
        van = one("objVan")
        if van and not house and var(van, "state") < 5:   # фургон: пляшки летять туди, де гравець стояв, — не стояти; з машини — вороги
            fire = min(self.all("objMolotov", "objBottleExplosion", "objBurningGuy"), key=dist, default=None)
            foe = min(self.all("objEnemy"), key=dist, default=None)
            if self.room != self.e.room or f - self.grid_at > 240:
                self.cells(p)
                self.grid_at, self.room, self.path_at = f, self.e.room, -999
            if var(van, "state") == 0 or fire is not None and dist(fire) < 90:
                t = fire if fire is not None and dist(fire) < 90 else van
                if dist(t) < 200:
                    evade(t.x, t.y)
                if foe is not None:
                    self.aim(pad, p, foe)
                    pad["rt"] = 255 if tap and sees(foe) else 0
                return True
            if foe is not None and dist(foe) < 200:
                return False
            guns = [i for i in lying if var(i, "ammo") > 0 and i.y < 370]
            if not (any(g in look for g in GUNS) and var(p, "ammo") > 0) and guns:
                return fetch(guns)
            if f % 60 == 0 or not getattr(self, "spot", None):
                self.spot = r.choice([(x, y) for x in range(80, 560, 32) for y in range(60, 340, 32) if self.fits(p, x, y)] or [(p.x, p.y)])
            self.walk(pad, p, *self.spot)
            return True

        chief = one("objChief")
        near = min(self.all("objEnemy"), key=dist, default=None)
        if chief and var(chief, "state") == 2 and not house and (near is None or dist(near) > 140):
            guns = [i for i in lying if var(i, "ammo") > 0]
            if any(g in look for g in GUNS) and var(p, "ammo") > 0:
                self.aim(pad, p, chief, 0.03)
                if sees(chief) and dist(chief) < 230:
                    pad["rt"] = 255 if tap else 0
                    away(chief, 1.4 if f % 80 < 40 else -1.4)
                else:
                    self.walk(pad, p, chief.x, chief.y)
                return True
            if guns:
                return fetch(guns)

        judge = one("objPrisoner")
        cell = one("objCellDoor")
        if judge and var(judge, "state") == 0 and not house and near is None and not chief:   # камера: двері — тригером упритул
            if cell and cell.solid:
                self.walk(pad, p, cell.x + 16, cell.y + 24)
                self.aim(pad, p, cell, 0.3)
                pad["lt"] = 255 if tap else 0
            else:
                self.walk(pad, p, 560, 160)
            return True
        if judge and var(judge, "state") >= 1 and not house and near is None:
            self.aim(pad, p, judge, 0.02)
            self.walk(pad, p, judge.x, judge.y)
            pad["rt"] = 255 if dist(judge) < 26 and tap else 0
            return True
        return False

    def step(self):
        e, r, f = self.e, self.r, self.e.frame
        pad = {"buttons": 0, "lx": 0, "ly": 0, "rx": 0, "ry": 0, "lt": 0, "rt": 0}
        ps = self.all("objPlayer")
        pulse = f % 20 < 2
        if not ps or self.all("objMaskMenu", "objPhoneConversation") or e.pending:
            if pulse:
                pad["buttons"] = A if r.random() < 0.9 else r.choice((X, B, Y, START))
            if r.random() < 0.05:
                pad["lx"], pad["ly"] = r.choice((-32767, 0, 32767)), r.choice((-32767, 0, 32767))
            return pad
        if r.random() < self.pause:
            pad["buttons"] |= START if r.random() < 0.5 else BACK
        p = ps[0]
        look = self.spr.get(int(p.sprite_index), "")
        gun = any(g in look for g in GUNS)
        ammo = p.u.get("ammo") or 0
        shield = "Shield" in look
        enemies = self.all("objEnemy", "objSwat", "objBoss1", "objBoss2", "objBoss4", "objPanther", "objBodyguard", "objChief", "objCEO",
                           "objPrisoner", "objHobo", "objMCEnemy")
        down = self.all("objKnockedOut")

        def dist(i):
            return math.hypot(i.x - p.x, i.y - p.y)

        if self.hunt and self.boss(pad, p, look):
            return pad

        def sees(i):
            return not any(e.on_line(s, p.x, p.y, i.x, i.y) for s in self.all("objSolid"))
        near = min(enemies, key=dist, default=None)
        if near is not None and dist(near) < 260:
            self.aim(pad, p, near)
            d = dist(near)
            if gun and ammo > 0 and f % 3 == 0 or d < 44:
                if d < 44 or f % 6 or sees(near):
                    pad["rt"] = 255 if (f // 4) % 2 or "M16" in look or "Uzi" in look else 0
            if gun and ammo <= 0 and d < 120 and f % 10 == 0:
                pad["lt"] = 255   # кинути порожню зброю
            if ammo > 0 and any(g in look for g in SHIELD) and not shield and d < 110 and r.random() < 0.04 and sees(near):
                pad["lt"], self.goal = 255, None   # збити кинутою, підняти її знову — і взяти щит
                self.regrab = f + 240
        elif r.random() < 0.02:
            pad["rx"], pad["ry"] = r.randint(-32767, 32767), r.randint(-32767, 32767)
        elif r.random() < 0.02:
            pad["rt"] = 255
        if shield and r.random() < 0.004:
            pad["lt"] = 255
        body = min(down, key=dist, default=None)
        if body is not None and dist(body) < 26 and f % 8 < 2:
            pad["buttons"] |= A
        if r.random() < 0.004:
            pad["buttons"] |= RSTICK
        if r.random() < 0.002:
            pad["buttons"] |= r.choice((A, B, X, Y, RB, LB))
        # мета
        if self.goal is None or self.goal.dead or self.goal not in e.main or f > self.goal_until:
            free = [w for w in self.all("objWeapon", "objSpecificWeapon") if self.bad.get(w.id, 0) < f]
            want = not gun or ammo <= 0
            if want and f < self.regrab and free:
                body, self.goal = None, min(free, key=dist)
            if want and f < self.regrab and free:
                pass
            elif body is not None and dist(body) < 160 and r.random() < 0.7:
                self.goal = body
            elif want and free and r.random() < 0.6:
                self.goal = min(r.sample(free, min(3, len(free))), key=dist)
            elif enemies and (self.hunt or r.random() < 0.85):
                self.goal = near if r.random() < 0.7 else r.choice(enemies)
            elif self.hunt and down:
                self.goal = body
            elif self.hunt and e.G.get("done") == 1 and self.all("objPlayerCarEnter"):
                self.goal = self.all("objPlayerCarEnter")[0]
            elif self.hunt and self.all("objTransitioner", "objTeleporter", "objElevator"):
                self.goal = r.choice(self.all("objTransitioner", "objTeleporter", "objElevator", "objPhone", "objPlayerCarEnter"))
            else:
                exits = self.all("objElevator", "objPlayerCarEnter", "objHospitalElevator", "objPhone", "objBossPhone", "objPlayerCar",
                                 "objNextRoom", "objHackComputer", "objGirlfriend", "objPuzzle", "objLetter")
                self.goal = r.choice(exits if exits and r.random() < 0.7 else [i for i in e.main if i is not p and not i.dead] or [p])
            self.goal_until = f + r.randint(120, 420)
        g = self.goal
        if g is not None:
            if e.objects[int(g.object_index)]["name"] in ("objWeapon", "objSpecificWeapon"):
                if dist(g) < (30 if self.hunt else 14) and f % 6 < 2:
                    pad["lt"] = 255
                    if dist(g) < (30 if self.hunt else 6):
                        self.goal = None
            back = near is not None and gun and ammo > 0 and dist(near) < 70 and r.random() < 0.6
            if back:
                pad["lx"], pad["ly"] = (-32767 if near.x > p.x else 32767), (32767 if near.y > p.y else -32767)
            else:
                self.walk(pad, p, g.x, g.y)
        return pad
