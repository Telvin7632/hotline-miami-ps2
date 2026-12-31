#!/usr/bin/env python3
"""Значки досягнень (D-97) — з кешу Steam-клієнта користувача, що купив гру; у git їх немає (docs/ARCHITECTURE.md, розділ 1).

    python3 -I tools/gm7dec/steam_icons.py --steam "/mnt/c/Program Files (x86)/Steam"
    python3 -I tools/gm7dec/steam_icons.py --fetch      # те саме з відкритого сервера Steam (збирач для Windows, R9.1)

1. файли з appcache/achievementscache/219150 (кеш з'являється, коли в Steam відкрито список досягнень гри) або з сервера Steam копіюються
   в raw_dump/steam_ach. Назви файлів — sha1 вмісту; їх перелік — ICONS (зі схеми appcache/stats/UserGameStatsSchema_219150.bin);
2. raw_dump/steam_ach → build/extracted/steam_icons/<N>.png у порядку TABLE (gmlc/achievements.py); N = 35 — спільний «ще не відкрито».
      m<N>.png — той самий значок 16×16 для плашки під час гри. Другий крок робить і extract_all.py.
Файли — JPEG 64×64: піксель-арт 32×32, збільшений рівно вдвічі. Тут — назад: середнє блоку 2×2, далі палітра (шум JPEG).
"""
import argparse
import hashlib
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
ROOT = os.path.dirname(os.path.dirname(HERE))
RAW = os.path.join(ROOT, "raw_dump", "steam_ach")
SCHEMA = "UserGameStatsSchema_219150.bin"
RENAMED = {"ACH_ACHIEVEMENT_WHORE": "ACH_TROPHY_WHORE"}   # у Steam перше досягнення зветься так
SIZE, COLORS = 32, 32
URL = "https://cdn.cloudflare.steamstatic.com/steamcommunity/public/images/apps/219150/%s.jpg"
# sha1 значків у порядку TABLE (gmlc/achievements.py), останній — спільний «ще не відкрито»; звіряє зі схемою test_achieve.py
ICONS = """
33b64f95ae89bfd7f305a1fd19ab119b8d691ac2 20917c6b4638be28909a721702effd1452811ed6 836f00d63afd72deb3f55fc44c27ce106a0dd157
d5a6850b54add0fb769cfe3fbaba03783b855595 ec17dac62f257dae694b039058651cb91e58bbd8 007faddcfc21b18679bfe50a7ef16dad8f0e2bd8
d6d67232862773af827274133b664e2c61579134 62f28f03f01848e10632ac0da569f829c0f84604 4a0f5f95cd2dae28ac23755a15ae524281f50691
a1c591495f0b77a272eb2d3284cb6b3d061b55ea 3d1a1b1244edc36f80d4433dd893683200527f7d b7704c6f5c1937af1ce22ec2a6b4c8de844ff848
b142f6c5129d715b5f72ae8508877312ce122fc1 8169bbcda355b222434113e918e3e407955cc178 603c900019554f0a7681f4a168d326d4226f5e80
39099f09c7f01a551639b33361b3bc7d2f52594d 29a8fd8019604edfbfcf7c093a1ca698486a2f6e 09f0ec4268aada8e5841334bfa2dedf7f2272b61
5220e04897be8d0930e2de60d72ef0626441d191 5d36ec2d06c0b3ab82fc59ae96a5988e4d931391 eb7984e5ff13bb2dea79c4ac55f0aaa0d1c3fd0f
95c5ab52f55595925344da95183c74f47d463d3a 9431c813a2bf925765943f42ec1b2119f1e4eb69 ef719707a9fbbe7ea9d374473e0eec42e085433a
b465c802810477b72c80f1db88da28f790ab12b9 d748fe963c4cb65833c143bd111a0a8df2c272ef c9a6cf97a1b8edd0160ed37ea946a17b2845d5bf
56380f0516cc9a41e959543d0d17f85601357064 2778bcc507c5e065608a303cea86cf68a02ef73d 1da218bd2ee270aa13a0278dcdade84c6d4ba75f
d50298b3693340097293853e50319886d3609457 d3a7a6ed0616921210a60c4662def5a071039d1e a242059404af9463861febdc53aada3afda96084
ab8a7a4b855b7d4173eadb5ba05d9b8e7cf44598 3909d7641ab8d5e99865ff087c46be97c27ffc6d 59a9bf6da63099a7e049442de963c41c3b98ff4e
""".split()


def schema(data: bytes) -> dict:
    """{досягнення: (sha1 значка, sha1 сірого)}"""
    out = {}
    marks = list(re.finditer(rb"\x01name\x00(ACH_[^\x00]+)\x00", data))
    for m, end in zip(marks, [x.start() for x in marks[1:]] + [len(data)]):
        part = data[m.end():end]
        a, b = (re.search(rb"\x01" + k + rb"\x00([0-9a-f]{40})\.jpg\x00", part) for k in (b"icon", b"icon_gray"))
        name = m[1].decode()
        out[RENAMED.get(name, name)] = (a[1].decode(), b[1].decode())
    return out


def by_content(folder: str) -> dict:
    """{sha1 вмісту: шлях} — імена файлів у кеші Steam інші"""
    out = {}
    for n in os.listdir(folder):
        p = os.path.join(folder, n)
        if os.path.isfile(p):
            with open(p, "rb") as f:
                out[hashlib.sha1(f.read()).hexdigest()] = p
    return out


def collect(steam: str, raw: str = RAW) -> int:
    """З кешу Steam-клієнта; скільки значків бракує"""
    folder = os.path.join(steam, "appcache", "achievementscache", "219150")
    have = by_content(folder) if os.path.isdir(folder) else {}
    os.makedirs(raw, exist_ok=True)
    for h in set(ICONS) & set(have):
        shutil.copyfile(have[h], os.path.join(raw, h + ".jpg"))
    return len(missing(raw))


def missing(raw: str = RAW) -> list:
    have = by_content(raw) if os.path.isdir(raw) else {}
    return [h for h in ICONS if h not in have]


def fetch(raw: str = RAW, timeout: float = 15.0) -> int:
    """Чого бракує — з сервера Steam; вміст звіряється за sha1"""
    import urllib.request
    os.makedirs(raw, exist_ok=True)
    for h in missing(raw):
        with urllib.request.urlopen(URL % h, timeout=timeout) as r:
            data = r.read(1 << 20)
        if hashlib.sha1(data).hexdigest() != h:
            raise ValueError(f"icon {h}: different contents")
        with open(os.path.join(raw, h + ".jpg"), "wb") as f:
            f.write(data)
    return len(missing(raw))


def pixel_art(path: str):
    from PIL import Image
    im = Image.open(path).convert("RGB")
    if im.size != (2 * SIZE, 2 * SIZE):
        raise ValueError(f"{path}: {im.size}, expected 64×64")
    im = im.resize((SIZE, SIZE), Image.BOX)
    return im.quantize(COLORS, method=Image.MEDIANCUT, kmeans=8, dither=Image.NONE).convert("RGBA")


def export(out_dir: str, raw: str = RAW) -> int:
    from PIL import Image
    files = by_content(raw)
    os.makedirs(out_dir, exist_ok=True)
    for k, h in enumerate(ICONS):
        im = pixel_art(files[h])
        im.save(os.path.join(out_dir, "%d.png" % k))
        if k < len(ICONS) - 1:   # для плашки під час гри — удвічі менший, теж середнім блоку 2×2
            im.resize((SIZE // 2, SIZE // 2), Image.BOX).save(os.path.join(out_dir, "m%d.png" % k))
    return len(ICONS)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--steam", help="folder of the Steam client; without it and without --fetch only step 2 runs")
    ap.add_argument("--fetch", action="store_true", help="download what is missing from Steam's public server")
    a = ap.parse_args()
    if a.steam and collect(a.steam) and not a.fetch:
        raise SystemExit("some icons are not in the Steam cache: open the game's achievement list in Steam or add --fetch")
    if a.fetch:
        fetch()
    print("[steam_icons] icons:", export(os.path.join(ROOT, "build", "extracted", "steam_icons")))
