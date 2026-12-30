"""Накладка «інтерфейс біля видимого краю» (DEVIATION(D-80), рішення автора 2026-12-19).

Режими екрана PS2, що обрізають край картинки («ціле 2×»: видно 320×224 пікселі світу з 399×255), ховали інтерфейс,
який гра малює біля країв view. Вимога автора: елементи ЗСУВАТИ, не змінюючи масштабу (інакше пікселі лягають
«драбинками»); виняток — назва меню (364 пікселі завширшки, не вміщується), її лишено зменшеною.

Накладка не змінює жодного виразу гри: навколо рядків малювання вставляються виклики наших вбудованих функцій
(src/gm/draw.c), які зсувають проєкцію наступних малювань на цілі пікселі світу:
  hm_anchor(h, v)       h: −1 лівий край, 1 правий, 0 — без зсуву; v: −1 верх, 1 низ, 0. (0, 0) — повернути проєкцію гри.
                        Зсув = обрізане з цього боку, тож відступ елемента від видимого краю — як в оригіналі від краю view.
                        v: ±2 — плашки бою: у 240p не ближче до краю, ніж у 480i (рамка ТВ, D-78), і в масштабі 320 / 399 відносно
                        свого кута — та сама частка екрана, що в оригіналі (автор, 2026-12-22).
  hm_anchor_fit(x, s)   лівий край для напису s, що стоїть на x: менше, якщо інакше він вийшов би за правий край;
  hm_anchor_text(a,b,j) лівий нижній край для репліки з рядків a, b (j = 0 — два окремі питання).
Написи, ширші за видиму область:
  hm_line(n, a, b)      репліка — перенос обох рядків разом по словах, до трьох рядків по 300 пікселів;
  hm_tight(w, n)        назви частин (малюються по літері) — крок літер менший на 1–3 пікселі;
  hm_row_x, hm_row_y    те саме, але переклад має «#» — кожен рядок посередині, один під одним;
  hm_fit_text(s)        титри — перенос по словах;
  hm_fit_scale(w,x,y,v) назва меню, назви глав (до 370 пікселів, літера ≈ 40 — інакше не вміщуються), одна умова в
                        «Controls» і написи, які гра й так малює зі змінним масштабом, — масштаб відносно (x, y).
  hm_two(s, k, поля, д) переклад, ширший за екран (з ростом k), — у два рядки (D-101; lang.c); англійський — як є
  hm_base_font(f)       draw_set_font(f), але для мов порту — шрифт самої гри: написи, які порт лишає англійськими (D-105; lang.c)
  hm_pick(s, t, x0, x1) t замість s, якщо переклад s не вміщується від x0 до x1
  hm_anchor_right(x,y,w) правий край на x, правий низ; w, ширше за видиме, — зменшене відносно (x, y): велика назва бонусу
  hm_rows(n, m)         m замість n рядків списку, коли верх і низ обрізано.
Без обрізання (усі інші режими, ПК) вони нічого не роблять, тож малювання й логіка — як в exe. Опорні рядки GML
перевіряються за кількістю: інші дані гри — помилка генерації.
"""
import re


class HudError(RuntimeError):
    pass


def _lines(src):
    return src.replace("\r\n", "\n").split("\n")


def _wrap(lines, rx, h, v, count, what):
    """Кожен рядок, де знайдено rx, — між hm_anchor(h,v) і hm_anchor(0,0)."""
    out, n = [], 0
    for x in lines:
        if re.search(rx, x) and not x.strip().startswith("//"):
            n += 1
            out += [f"hm_anchor({h},{v})", x, "hm_anchor(0,0)"]
        else:
            out.append(x)
    if n != count:
        raise HudError(f"накладка інтерфейсу: {what}: {rx!r} — очікувалось {count}, знайдено {n}")
    return out


def _around(lines, first, last, before, what, after="hm_anchor(0,0)"):
    """before — перед першим рядком із first, after — за першим (не раніше нього) рядком із last (None — без after)."""
    a = [i for i, x in enumerate(lines) if re.search(first, x)]
    if not a:
        raise HudError(f"накладка інтерфейсу: {what}: немає {first!r}")
    a = a[0]
    if last is None:
        return lines[:a] + [before] + lines[a:]
    b = [i for i in range(a, len(lines)) if re.search(last, lines[i])]
    if not b:
        raise HudError(f"накладка інтерфейсу: {what}: немає {last!r} після {first!r}")
    b = b[0]
    return lines[:a] + [before] + lines[a:b + 1] + ([after] if after else []) + lines[b + 1:]


_AMMO = r"view_hview\[0\]-ammoy"


def score_story(src):
    """scrScoreDrawStory: очки — правий верх, патрони — лівий низ, підказка — низ."""
    w = "scrScoreDrawStory"
    t = _lines(src)
    t = _wrap(t, r"^draw_(rectangle|text_transformed)\(view_wview\[0\]-18-string_width\(scorestring\)", 1, -2, 3, w)
    t = _wrap(t, _AMMO, -1, 2, 3, w)
    t = _wrap(t, r"^if finish=1 draw_", 0, 2, 3, w)
    return "\n".join(t)


def story_ammo(src):
    """scrStoryDrawAmmo: патрони в домах — лівий низ."""
    return "\n".join(_around(_lines(src), r"^draw_text_transformed\(8\+1,", r"^draw_text_transformed\(view_hview\[0\]-8,view_hview",
                             "hm_anchor(-1,2)", "scrStoryDrawAmmo"))


def dialogue(src, talks, hangs, what):
    """Діалог (телефон, фінал): панель із портретом — правий край, нижня смуга — низ, репліка — лівий низ.
    talks — місць із реплікою, hangs — панелей усього (розмова й завершення)."""
    out, bar, panels, texts = [], False, 0, 0
    lines = _lines(src)
    i = 0
    while i < len(lines):
        x = lines[i]
        s = x.strip()
        if s.startswith("draw_triangle_color(view_wview[0]-phonex,0,view_wview[0],0,"):
            out += ["hm_anchor(1,0)", x]
            bar = True
            panels += 1
        elif s.startswith("draw_sprite_ext(sprPhoneLine,0,view_wview[0]-phonex,"):
            out += [x, "hm_anchor(0,0)"]
        elif bar and s == "draw_rectangle(0,view_hview[0],view_wview[0],view_hview[0]-blackx*1.5,0)":
            out += ["hm_anchor(0,1)", x, "hm_anchor(0,0)"]
            bar = False
        elif "view_wview[0]-phonex+128" in s:   # портрет — і вгору разом із нижньою смугою: він стоїть на ній
            m = re.match(r"draw_sprite_ext\((\w+(?:\.\w+)?),", s)
            if not m:
                raise HudError(f"накладка інтерфейсу: {what}: портрет — {s!r}")
            out += [f"hm_anchor_face({m[1]})", x, "hm_anchor(0,0)"]
        elif s.startswith("draw_text(17,view_hview[0]-57,"):
            n1, n2 = s, lines[i + 1].strip()
            if not n2.startswith("draw_text(17,view_hview[0]-39,"):
                raise HudError(f"накладка інтерфейсу: {what}: другий рядок репліки — {n2!r}")
            a1, a2 = (n[len("draw_text(17,view_hview[0]-57,"):-1] for n in (n1, n2))
            join = 0 if "question1" in a1 else 1
            end = next((k for k in range(i, min(i + 8, len(lines))) if "view_hview[0]-40.5-" in lines[k]), None)
            if end is None:
                raise HudError(f"накладка інтерфейсу: {what}: немає кінця репліки")
            block = lines[i:end + 1]
            if join:   # рядки репліки — через hm_line (питання обирають окремо — без переносу)
                for arg, k in ((a1, 1), (a2, 2)):
                    if sum(z.rstrip().endswith("," + arg + ")") for z in block) != 2:
                        raise HudError(f"накладка інтерфейсу: {what}: рядок {k} репліки — не двічі")
                    block = [z.rstrip()[:-len(arg) - 1] + f"hm_line({k},{a1},{a2}))"
                             if z.rstrip().endswith("," + arg + ")") and "hm_line(" not in z else z for z in block]
            out += [f"hm_anchor_text({a1},{a2},{join})"] + block + ["hm_anchor(0,0)"]
            texts += 1
            i = end
        else:
            out.append(x)
        i += 1
    if (texts, panels) != (talks, hangs) or bar:
        raise HudError(f"накладка інтерфейсу: {what}: реплік {texts} / {talks}, панелей {panels} / {hangs}")
    return "\n".join(out)


def effector_house(src):
    """Дім: діалог, «R TO RESTART!» (rmSequence12b) і «GO TO CAR!» — лівий низ."""
    w = "objEffectorHouse Draw"
    t = _wrap(_lines(dialogue(src, 1, 2, w)), _AMMO, -1, 2, 6, w)
    return "\n".join(t)


_SUN = ("if hm_rows(0,1) {draw_set_color(c_black) draw_rectangle(view_xview[0],view_yview[0]+view_hview[0]-39,"
        "view_xview[0]+view_wview[0],view_yview[0]+view_hview[0]-38,0)}")


def score_details_step(src):
    """Подробиці очок: верхні написи — верх / кути, список і оцінка — правий низ (список коротший: 11 рядків із 13)."""
    w = "objScoreDetails Step"
    # переклад: назва рівня заходила б на «СТИЛЬ ГРИ:» посередині — тоді без слова «РІВЕНЬ» (hm_pick, D-101)
    level = "\"LEVEL: \"+'\"'+level+'\"'"
    src = _replace(src, level + "+\"#TIME: \"", f"hm_pick({level},'\"'+level+'\"',12,200-string_width(\"PLAY STYLE:\")*0.5)+\"#TIME: \"", 2, w)
    t = _lines(src)
    t = _around(t, r"^i=0 repeat \(7\) \{", None, "hm_anchor(0,-1)", w)
    t = _around(t, r"^draw_text\(12,22,", r"^draw_text\(11,22,", "hm_anchor(-1,-1)", w)
    t = _around(t, r"^draw_text\(387,22,", r"^draw_text\(388,22,", "hm_anchor(1,-1)", w, "hm_anchor(0,-1)")
    t = _around(t, r"^draw_set_font\(fntFeats\)", r"^surface_reset_target\(\)", "hm_anchor(1,1)", w, None)
    # назва в списку, ширша за місце ліворуч («ВБИВСТВО З МИЛОСЕРДЯ» — 270), — трохи правіше: праворуч є запас
    t = [x.replace("draw_text(350-string_width(mystring)*0.5+", "draw_text(350+hm_over(string_width(mystring),93)-string_width(mystring)*0.5+") for x in t]
    t = _around(t, r"^draw_set_font\(fntChapter\)", None, "hm_anchor_right(350,210,string_width(mystring)*0.75)", w)   # місцями з наступним
    k = [i for i, x in enumerate(t) if x.startswith("hm_anchor_right(")][0]
    t[k:k + 2] = t[k + 1], t[k]
    k = [i for i, x in enumerate(t) if x.strip() == "if times>13 times=13"]
    if len(k) != 1:
        raise HudError(f"накладка інтерфейсу: {w}: межа 13 рядків — знайдено {len(k)}")
    t[k[0]] = "if times>hm_rows(13,11) times=hm_rows(13,11)"
    return "\n".join(t)


def score_details_draw(src):
    """Оцінка: край «сонця» (низ 153.6 + 63 = 216.6) на 0.6 пікселя нижчий за смугу неба (216) — у 480i це крапка 3×1 на чорному.
    DEVIATION(D-80): після сонця — чорний рядок під смугою (рішення автора 2026-12-21)."""
    return "\n".join(_around(_lines(src), r"^global\.color=merge_color\(color3,color1,0\.5\)", None, _SUN,
                             "objScoreDetails Draw"))


# Puzzle у два рядки (draw.c: hm_puzzle_rows): перші 8 комірок (x 30…188) і другі 8 (212…370) — обидві вісімки на 121…279, рядки — на
# 104 і 136 (літера 20 пікселів, у грі літери — від 64 до 192); літери й курсор — у видимих 40…360
_PUZZLE = {
    "create": "if hm_puzzle_rows() {with objLetterSocket {if x<200 {x+=91 y=104} else {x-=91 y=136}}}",
    "letter": "if hm_puzzle_rows() {if my_id.x<52 my_id.x=52 if my_id.x>348 my_id.x=348}",
    "cursor": "if hm_puzzle_rows() {if mousex<44 mousex=44 if mousex>356 mousex=356 if mousey<52 mousey=52 if mousey>204 mousey=204}",
}


def puzzle_create(src):
    return "\n".join(_around(_lines(src), r"^if global\.puzzledone=0 scrCreateLetters\(\)", None, _PUZZLE["create"], "objPuzzle Create"))


def puzzle_letters(src):
    t = _lines(src)
    k = [i for i, x in enumerate(t) if x.strip() == "my_id.image_index=letter[i]"]
    if len(k) != 1:
        raise HudError("накладка інтерфейсу: scrCreateLetters: немає рядка з літерою")
    return "\n".join(t[:k[0] + 1] + [_PUZZLE["letter"]] + t[k[0] + 1:])


def puzzle_step(src):
    return "\n".join(_around(_lines(src), r"^if off=1 \{", None, _PUZZLE["cursor"], "objPuzzle Step"))


def score_stats_draw(src):
    """Скільки очок до нової зброї: переклад, ширший за екран (німецькою й польською — до 330), — у два рядки, на 10 вище (hm_two, D-105)"""
    w = "objScoreStats Draw"
    src = _replace(src.replace("\r\n", "\n"), "\nif allguns=1 text='' else {\n", "\nif allguns=1 text='' else {\nvar hm_t,hm_y; hm_t=hm_two(text,1,16,0) hm_y=0 if string_height(hm_t)>string_height(\"0\") hm_y=10\n", 1, w)
    for d in ("", "+1"):
        src = _replace(src, f"view_hview[0]-24{d},text)", f"view_hview[0]-24-hm_y{d},hm_t)", 1, w)
    return "\n".join(_wrap(_lines(src), r"^draw_text\(view_wview\[0\]/2(\+1)?,view_hview\[0\]-24", 0, 1, 2, w))


def score_stats_step(src):
    """Підсумковий рахунок (гра малює його з масштабом 0.65…0.7) — разом із рядком про зброю під ним (score_stats_draw)."""
    return "\n".join(_around(_lines(src), r"^if global\.myscore<real\(string_digits\(parscore\)\) color1=c_red", None,
                             "hm_fit_scale(string_width(string(global.myscore)+parscore)*0.7,200,view_hview[0]-64,1)",
                             "objScoreStats Step"))


def mask_unlock_step(src):
    """«NEW MASK» (ширина разом із шарами — до 1.15): переклад, ширший за екран, — дрібніший (гра й так малює його зі змінним масштабом); два рядки
    закрили б саму маску. Англійська й назви масок уміщуються."""
    return "\n".join(_around(_lines(src), r"^repeat \(draws\)", None, "hm_fit_scale(string_width(text)*1.17,room_width/2,room_height*0.75,0)", "objMaskUnlock Step"))


def weapon_unlock_step(src):
    """Нова зброя: переклад, ширший за екран разом із шарами (до 1.22), — у два рядки (hm_two, D-101), перший — на пів рядка вище"""
    w = "objWeaponUnlock Step"
    src = _replace(src, "room_height-room_height*0.15+i*0.5,gun[current],", "room_height-room_height*0.15+hm_row_y(hm_t,0)+i*0.5,hm_t,", 1, w)
    t = _wrap(_lines(src), r"^draw_text_transformed\(room_width/2,room_height\*0\.15-", 0, -1, 1, w)
    # «DOUBLE-BARREL SHOTGUN» — 364 пікселі, пульсує 1…1.22
    return "\n".join(_around(t, r"^texts=\(7\+lengthdir_x\(15,dir\*3-180\)\)\*factor", None,
                             "var hm_t; hm_t=hm_two(gun[current],1.22,0,1)\nhm_fit_scale(string_width(hm_t)*1.1,room_width/2,room_height-room_height*0.15,1)", w))


def weapon_unlock_draw(src):
    w = "objWeaponUnlock Draw"
    t = _wrap(_lines(src), r"^draw_rectangle\(0,0,room_width,45\+factor\*40,0\)", 0, -1, 1, w)
    return "\n".join(_wrap(t, r"^draw_rectangle\(0,room_height-45-factor\*40,", 0, 1, 1, w))


def _replace(src, a, b, count, what):
    if src.count(a) != count:
        raise HudError(f"накладка інтерфейсу: {what}: {a!r} — очікувалось {count}, знайдено {src.count(a)}")
    return src.replace(a, b)


def controls_step(src):
    """Керування: умова «(close to fallen enemy)» — 356 пікселів. Назва дії в перекладі — до 275, а шари ростуть до 1.21: як у виборі глави."""
    move = "draw_text_transformed(room_width/2,room_height*0.28-i*0.5,move[select],1+i*0.01,1+i*0.01,0)"
    src = _replace(src, move, f"if hm_lang()>0 hm_text_grow(room_width/2,room_height*0.28-i*0.5,move[select],1+i*0.01) else {move}", 1, "objShowControls Step")
    return "\n".join(_around(_lines(src), r"^draw_text_transformed\(room_width/2\+1,room_height\*0\.75\+1,condition", None,
                             "hm_fit_scale(string_width(condition[select]),room_width/2,room_height*0.75,0)", "objShowControls Step"))


# D-93: дим титрів — у 6 разів менше сховище з білінійною вибіркою; чорні смуги гри (0…60 і 196…256) плюс нахил ±2° — потрібні
# рядки 50…206 світу, тобто 150…618 поверхні ×3. Плівка з датою — у 3 рази (піксель світу), уся.
_FX = {"credits": "hm_surf_fx(6,1,150,618)", "rewind": "hm_surf_fx(3,0,0,0)", "off": "hm_surf_fx(1,0,0,0)"}
_FX_LINE = r"^(global\.surf[23]|surf)=surface_create\(room_width\*3,room_height\*3\)$"


def _fx(src, mode, count, what):
    out, n = [], 0
    for x in _lines(src):
        if re.match(_FX_LINE, x.strip()):
            out += [_FX[mode], x, _FX["off"]]
            n += 1
        else:
            out.append(x)
    if n != count:
        raise HudError(f"накладка інтерфейсу: {what}: поверхонь {n}, очікувалось {count}")
    return "\n".join(out)


def credits_create(src):
    return _fx(src, "credits", 2, "objCredits Create")


def rewind_create(src):
    return _fx(src, "rewind", 1, "objDateRewind Create")


def credits_step(src):
    """Титри: «Jonatan Soderstrom» — 365 пікселів, у два рядки. Список подяк — без обходу невидимих рядків (D-93)."""
    w = "objCredits Step"
    t = _replace(src, ",credit[current])", ",hm_fit_text(credit[current]))", 1, w)
    for d in ("+1", ""):
        a = f"(room_width/2{d},room_height-floor(credit_y){d},creditlist)"
        t = _replace(t, "draw_text" + a, "hm_text_lines" + a, 1, w)
    return _fx(t, "credits", 2, w)


def credits_height(what, count):
    """string_height(creditlist) щокадру — без ширин (D-93)"""
    return lambda src: _replace(src, "string_height(creditlist)", "hm_text_height(creditlist)", count, what)


def title_step(src):
    """Меню: назва (sprTitle, bbox 17…380, зі слідом) — зменшена (рішення автора 2026-12-19); пункти й контур — ні."""
    return "\n".join(_around(_lines(src), r"^if coldir>90 \{", r"^draw_sprite_ext\(sprTitle,0,x,y,1,1,lengthdir_y\(5,dir\*4\),color,1\)",
                             "hm_fit_scale(362,x,y,0)", "objTitle Step", None))


# Написи, які порт Updated кожною мовою лишає англійськими й малює порожнистими літерами гри (fntLevelSelect = fntMenu exe, fntChapter,
# fntBikerCredits), а не шрифтом мови (D-105): {(об'єкт, подія) або скрипт: шрифти}. У лікарні порт лишив fntMenu — там назва була б іншою, ніж
# у решті глав, тож шрифт той самий, що всюди.
BASE_FONTS = {("objLevelSelect", "Step"): ("fntMenu",), ("objLevelTitle", "Step"): ("fntMenu", "fntChapter"), ("objMCLevelTitle", "Step"): ("fntMenu", "fntChapter"),
              ("objHospitalTitle", "Step"): ("fntMenu", "fntChapter"), ("objScoreStats", "Step"): ("fntChapter",), ("objBikeEnding", "Draw"): ("fntDate",),
              "scrDrawMaskMenu": ("fntMenu",)}


def base_fonts(src, fonts, what):
    for f in fonts:
        src, n = re.subn(rf"\bdraw_set_font\({f}\)", f"hm_base_font({f})", src)
        if not n:
            raise HudError(f"накладка інтерфейсу: {what}: немає draw_set_font({f})")
    return src


def level_title_step(what):
    """Назва глави (fntChapter, до 370 пікселів) і «… CHAPTER» над нею (до 358). Переклад, ширший за екран («ГАРЯЧЕ Й ВАЖКО» — 521), — у два
    рядки: другий під першим (hm_two, D-101)."""
    def fn(src):
        n = src.replace("\r\n", "\n")
        for a in ("string_width(global.title)", "string_length(global.title)", "string_copy(global.title,"):
            n = _replace(n, a, a.replace("global.title", "hm_t"), 1, what)
        # два рядки (по 46 пікселів) — на 8 вище разом із «… РОЗДІЛ»: інакше низ другого ховає чорна смуга (від 192), а смуга неба — від 54
        n = _replace(n, "\ndraw_set_font(fntMenu)\n", "\nvar hm_t,hm_up; draw_set_font(fntChapter) hm_t=hm_two(global.title,1,16,0) hm_up=0 if hm_row_y(hm_t,0)<0 hm_up=8"
                     "\ndraw_set_font(fntMenu)\n", 1, what)
        for d in ("(x+1,y-35", "(x,y-36"):
            n = _replace(n, f"draw_text{d},global.pretitle)", f"draw_text{d}-hm_up,global.pretitle)", 1, what)
        n = _replace(n, "\nstr=string_copy(hm_t,1+i,1)\n", "\nstr=string_copy(hm_t,1+i,1)\nstart_x=hm_row_x(hm_t,i,start_x,0)\n", 1, what)
        n = _replace(n, "draw_text(x+start_x+lengthdir_x(ii,tempdir),y+", "draw_text(x+start_x+lengthdir_x(ii,tempdir),y+hm_row_y(hm_t,i)-hm_row_y(hm_t,0)-hm_up+", 1, what)
        t = _around(_lines(n), r"^draw_text\(x\+1,y-35-hm_up,global\.pretitle\)", None,
                    "hm_fit_scale(string_width(global.pretitle),x,y-36,0)", what)
        return "\n".join(_around(t, r"^repeat \(string_length\(hm_t\)\) \{", None,
                                 "hm_fit_scale(string_width(hm_t),x,y,0)", what))
    return fn


def hint_draw(what):
    """Підказка внизу картки глави: деякими мовами порту вона довша за екран (французькою — 345 пікселів із 320) — у два рядки (hm_two, D-105)"""
    return lambda src: _replace(src, ",hint[myhint])", ",hm_two(hint[myhint],1,16,0))", 5, what)


def mc_title_draw(src):
    """Глави 16–19: об'єкт назви стоїть на x = 208, а в решти глав — на 200, посередині кімнати (так і в exe, і в порту). На повній ширині
    (399) цього не видно, на обрізаній (320) назва впиралась у правий край (автор, 2026-12-29) — тоді поверхня з написом на 8 лівіше."""
    out, n = re.subn(r"draw_surface_ext\(global\.surf1,(-?\d),", r"draw_surface_ext(global.surf1,\1+hm_rows(0,room_width/2-x),", src)
    if n != 5:
        raise HudError(f"накладка інтерфейсу: objMCLevelTitle Draw: шарів назви {n}")
    return hint_draw("objMCLevelTitle Draw")(out)


def level_select_step(src):
    """Вибір глави: «CHAPTER SEVENTEEN» — 319 пікселів, шари 1…1.21. Зменшувати не можна: у 240p з літер випадають рядки (автор, 2026-12-22)."""
    return _replace(src, "draw_text_transformed(room_width/2,room_height*0.28-i*0.5,chapter[select],1+i*0.01,1+i*0.01,0)",
                    "hm_text_grow(room_width/2,room_height*0.28-i*0.5,chapter[select],1+i*0.01)", 1, "objLevelSelect Step")


def band_step(src):
    """Гурти: літери розлітаються від (200, 112) і ростуть (до 1.1…1.8) — масштаб від ширини на початку розльоту."""
    return "\n".join(_around(_lines(src), r"^start_x=room_width/2-string_width\(band\[current\]\)/2", None,
                             "hm_fit_scale(string_width(band[current])*1.25,room_width/2,room_height/2-16,0)", "objBandCredits Step"))


def spaced(text, first, step, what):
    """Напис по літері: початок — правіше, крок — менший на hm_tight."""
    def fn(src):
        k = f"hm_tight(string_width({text}),string_length({text}))"
        t = _around(_lines(src), first, first, "", what, f"start_x+={k}*(string_length({text})-1)*0.5")
        return "\n".join(_around(t, step, step, "", what, f"start_x-={k}"))
    return fn


def part_draw(src):
    """Назва частини (малюється по літері): щільніші літери, а в перекладі — ще й рядки через «#» (D-101). Звук літери на «#» мовчить,
    як на пробілі. draw_y гра наприкінці цієї ж події переписує для сканліній, тож стан гри без «#» той самий."""
    w, t = "objPartTitle Draw", "global.parttitle[current]"
    s = spaced(t, r"^start_x=room_width/2-string_width\(global\.parttitle", r"^start_x\+=string_width\(mystring\)", w)(src)
    s = _replace(s, "room_height/2", "room_height/2+draw_y", 6, w)
    letter = f"string_copy({t},letter+1,1)="
    s = _replace(s, f'{letter}" "', f'{letter}" " or {letter}"#"', 1, w)
    line = f"mystring=string_copy({t},i+1,1)"
    return _replace(s, line, f"{line}\nstart_x=hm_row_x({t},i,start_x,room_width/2)\ndraw_y=hm_row_y({t},i)", 1, w)


def pause_surface(sets, reads, what, bars=0):
    """Меню паузи: текст — у швидку поверхню (draw.c: hm_pause_surf), чорні смуги — від видимого краю."""
    def fn(src):
        out = src
        for a, n in (("surface_set_target(global.surf1)", sets), ("draw_surface_ext(global.surf1,", reads),
                     ("surface_exists(global.surf1)", None)):
            if n is not None:
                _replace(out, a, a, n, what)
            out = out.replace(a, a.replace("global.surf1", "hm_pause_surf(global.surf1)"))
        t = _lines(out)
        if bars:
            t = _wrap(t, r"^draw_rectangle\(0,0,room_width\+1,44\*blacky,0\)", 0, -1, bars, what)
            t = _wrap(t, r"^draw_rectangle\(0,room_height-44\*blacky,", 0, 1, bars, what)
        return "\n".join(t)
    return fn


def pause_step(src):
    """Пункти паузи — від x = 144, вибраний — іще на 11 пікселів шарів. Переклад, довший за місце до краю («Wiederaufnehmen» — 213), зсуває весь список
    ліворуч; схований пункт (на екрані пазла — на 260 пікселів убік) довгим словом визирав би з-за краю — він ховається далі (D-105)."""
    w = "objPause Step"
    n = re.search(r"\ndraw_set_font\(fntMenu\)\ni=0\nii=0\nrepeat \(([^\n]*)\) \{\n", src.replace("\r\n", "\n"))
    if not n:
        raise HudError(f"накладка інтерфейсу: {w}: немає списку пунктів")
    s = pause_surface(2, 0, w)(src)
    s = _replace(s, "\ndraw_set_font(fntMenu)\n", "\ndraw_set_font(fntMenu)\nvar hm_dx,hm_w; hm_dx=0 i=0 "
                 f"repeat ({n[1]}) {{hm_w=hm_over(string_width(choice[i])+11,144) if hm_w>hm_dx hm_dx=hm_w i+=1}}\n", 1, w)
    s = _replace(s, "\nif select=i {\n", "\nhm_w=string_width(choice[i])+155 if hm_w<260 hm_w=260\nif select=i {\n", 1, w)
    s = _replace(s, "260*(1-factor)", "hm_w*(1-factor)", 8, w)
    return _replace(s, "room_width/2-56", "room_width/2-56-hm_dx", 3, w)


def mask_menu(src):
    """Меню масок: стовпчик, маски й написи — від видимого лівого краю (обрані маски починаються з −3…38 пікселя світу, а
    видно від 40). Горизонтальні смуги й затемнення країв — на весь екран, без зсуву."""
    w = "scrDrawMaskMenu"
    src = _replace(src, "\ndraw_set_font(fntDescription)\n", '\ndraw_set_font(fntDescription)\nvar hm_d; hm_d=0 if string_height("0")>12 hm_d=3\n', 1, w)   # японський опис вищий: заходив під назву
    src = _replace(src, "view_hview[0]/2+29", "view_hview[0]/2+29+hm_d", 2, w)
    t = _around(_lines(src), r"^draw_rectangle_color\(-48\+maskx\*4-32,", r"^draw_sprite_ext\(sprite_index,select,80,",
                "hm_anchor(-1,0)", w)
    t = _around(t, r"^draw_text\(150\+32\*9-maskx\*9-1,", r"^draw_text\(150\+32\*9-maskx\*9,view_hview\[0\]/2\+12,",
                "hm_anchor_fit(150,name[select])", w)
    return "\n".join(_around(t, r"^draw_text\(150\+32\*9-maskx\*9\+2,view_hview\[0\]/2\+29\+hm_d\+1,",
                             r"^draw_text\(150\+32\*9-maskx\*9\+1,view_hview\[0\]/2\+29\+hm_d,", "hm_anchor(-1,0)", w))


SCRIPTS = {"scrCreateLetters": puzzle_letters, "scrScoreDrawStory": score_story, "scrStoryDrawAmmo": story_ammo, "scrDrawMaskMenu": mask_menu}
EVENTS = {
    ("objEffectorHouse", "Draw"): effector_house,
    ("objEffectorHospital", "Draw"): lambda s: dialogue(s, 1, 2, "objEffectorHospital Draw"),
    ("objDizzy", "Draw"): lambda s: dialogue(s, 1, 2, "objDizzy Draw"),
    ("objFinalDialogue", "Draw"): lambda s: dialogue(s, 2, 2, "objFinalDialogue Draw"),
    ("objFinalDialogue2", "Draw"): lambda s: dialogue(s, 1, 2, "objFinalDialogue2 Draw"),
    ("objScoreDetails", "Step"): score_details_step,
    ("objScoreDetails", "Draw"): score_details_draw,
    ("objScoreStats", "Draw"): score_stats_draw,
    ("objScoreStats", "Step"): score_stats_step,
    ("objWeaponUnlock", "Step"): weapon_unlock_step,
    ("objMaskUnlock", "Step"): mask_unlock_step,
    ("objWeaponUnlock", "Draw"): weapon_unlock_draw,
    ("objShowControls", "Step"): controls_step,
    ("objCredits", "Create"): credits_create,
    ("objDateRewind", "Create"): rewind_create,
    ("objCredits", "Step"): credits_step,
    ("objCredits", "Draw"): credits_height("objCredits Draw", 1),
    ("objTitle", "Step"): title_step,
    ("objLevelTitle", "Step"): level_title_step("objLevelTitle Step"),
    ("objMCLevelTitle", "Step"): level_title_step("objMCLevelTitle Step"), ("objMCLevelTitle", "Draw"): mc_title_draw,
    ("objHospitalTitle", "Step"): level_title_step("objHospitalTitle Step"),
    ("objLevelTitle", "Draw"): hint_draw("objLevelTitle Draw"), ("objHospitalTitle", "Draw"): hint_draw("objHospitalTitle Draw"),
    ("objLevelSelect", "Step"): level_select_step,
    ("objPartTitle", "Draw"): part_draw,
    ("objBandCredits", "Step"): band_step,
    ("objBikeEnding", "Draw"): lambda s: s,
    ("objPuzzle", "Create"): puzzle_create,
    ("objPuzzle", "Step"): puzzle_step,
    ("objPause", "Step"): pause_step,
    ("objPause", "Draw"): pause_surface(0, 5, "objPause Draw", bars=1),
}


def apply(script_src: dict, objects: list) -> None:
    """Змінює на місці скрипти й коди подій (після накладки Updated)."""
    for name, fn in SCRIPTS.items():
        if name not in script_src:
            raise HudError(f"накладка інтерфейсу: немає скрипта {name}")
        script_src[name] = base_fonts(fn(script_src[name]), BASE_FONTS.get(name, ()), name)
    done = set()
    for o in objects:
        for e in o["events"]:
            fn = EVENTS.get((o.get("name"), e["type"]))
            if not fn:
                continue
            code = [a for a in e["actions"] if a["kind"] == 7 and a["args"]]
            if len(code) != 1:
                raise HudError(f"накладка інтерфейсу: {e['type']} {o['name']} — очікувалась одна дія з кодом")
            code[0]["args"][0] = base_fonts(fn(code[0]["args"][0]), BASE_FONTS.get((o["name"], e["type"]), ()), f"{o['name']} {e['type']}")
            done.add((o["name"], e["type"]))
    if done != set(EVENTS):
        raise HudError(f"накладка інтерфейсу: немає подій {sorted(set(EVENTS) - done)}")
