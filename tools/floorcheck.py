"""floorcheck.py КІМНАТА ДАМП.ppm [ПАРА.png] — звірка запеченої підлоги (global.surf3, scrSurfaceTiles) з еталоном.

Еталон: плитки глибин 1000 / 1000000 з build/extracted/rooms/КІМНАТА.json, накладені з PNG тайлсету на колір
очищення (2,2,2). Дамп — hm_gssim --dump-surf F:префікс (сховище масштабу 2/3 зводиться до розміру кімнати).
Вивід — клітинки 16x16 із середньою абсолютною різницею понад 40. Запуск з кореня репозиторію: python3 -I tools/floorcheck.py
Підлога запікається лише при global.loaded=1 або коли surf3 ще немає — інакше плитки малюються наживо
(тоді дамп порожній і перевірка не показова)."""
import json, sys, glob
from PIL import Image, ImageChops, ImageStat
room, dump = sys.argv[1], sys.argv[2]
X = 'build/extracted/'
r = json.load(open(X + f'rooms/{room}.json'))
bgs = json.load(open(X + 'backgrounds.json'))
imgs = {}
def bg(i):
    if i not in imgs:
        f = glob.glob(X + f'backgrounds/*__{i}.png')
        imgs[i] = Image.open(f[0]).convert('RGBA')
    return imgs[i]
W, H = r['width'], r['height']
ref = Image.new('RGBA', (W, H), (2, 2, 2, 255))
tiles = [t for t in r['tiles'] if t['depth'] in (1000, 1000000)]
tiles.sort(key=lambda t: -t['depth'])   # більша глибина — раніше; та сама — порядок у кімнаті (стабільно)
for t in tiles:
    src = bg(t['background']).crop((t['tile_x'], t['tile_y'], t['tile_x'] + t['width'], t['tile_y'] + t['height']))
    xs, ys = t.get('xscale', 1), t.get('yscale', 1)
    if xs != 1 or ys != 1:
        src = src.resize((max(1, round(t['width'] * xs)), max(1, round(t['height'] * ys))), Image.NEAREST)
    x, y = t['x'], t['y']
    if x < 0 or y < 0:   # alpha_composite не приймає від'ємне призначення: обрізати вихід за край (аудит 2026-12-16)
        src = src.crop((max(0, -x), max(0, -y), src.width, src.height))
        x, y = max(0, x), max(0, y)
    if src.width > 0 and src.height > 0:
        ref.alpha_composite(src, (x, y))
d = Image.open(dump).convert('RGB')
sx, sy = d.width / W, d.height / H
dd = d.resize((W, H), Image.NEAREST)
diff = ImageChops.difference(ref.convert('RGB'), dd)
bad = []
for cy in range(0, H, 16):
    for cx in range(0, W, 16):
        m = ImageStat.Stat(diff.crop((cx, cy, cx + 16, cy + 16))).mean
        if sum(m) / 3 > 40: bad.append((cx, cy, round(sum(m) / 3)))
print(room, 'cells', (W // 16) * (H // 16), 'bad', len(bad), bad[:12])
if len(sys.argv) > 3:
    c = Image.new('RGB', (W * 2 + 8, H)); c.paste(ref.convert('RGB'), (0, 0)); c.paste(dd, (W + 8, 0)); c.save(sys.argv[3])
