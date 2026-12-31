#!/usr/bin/env python3
"""Звук для рантайму (R7): build/game/sfx.bin (банк ADPCM SPU2), music/*.hms (PCM 48 кГц), gm_sounds.inc (довжини й рівні).

    python3 -I tools/gmlc/pack_audio.py [-o build/game] [--music raw_dump/music] [--no-music] [--jobs N]

Ефекти — з build/extracted/sounds (exe гри). Музика — *.ogg з теки Steam, скопійовані в raw_dump/music; без них гра працює, але без
музики. Обробку, зокрема розкодування Ogg Vorbis, робить tools/audio/hm_audio.c: збирається тут же, а в збирачі для Windows (R9.1) —
готовий, шлях у HM_AUDIO. Похідне від гри — поза git.
"""

import argparse
import concurrent.futures
import glob
import json
import math
import os
import re
import struct
import subprocess
import sys

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(TOOLS)
EXTRACTED = os.path.join(ROOT, "build", "extracted")
sys.path.insert(0, TOOLS)

from gmlc import overlay_assets  # noqa: E402

SPU_BANK_MAX = 2 * 1024 * 1024 - 0x5040   # SND_BANK_MAX, src/platform/snd/snd_format.h


def build_tool():
    if os.environ.get("HM_AUDIO"):
        return os.environ["HM_AUDIO"]
    src = os.path.join(TOOLS, "audio", "hm_audio.c")
    hdr = os.path.join(ROOT, "src", "platform", "snd", "snd_format.h")
    out = os.path.join(ROOT, "build", "tools", "hm_audio")
    vorbis = os.path.join(TOOLS, "audio", "stb_vorbis.c")
    if not os.path.exists(out) or os.path.getmtime(out) < max(map(os.path.getmtime, (src, hdr, vorbis))):
        os.makedirs(os.path.dirname(out), exist_ok=True)
        subprocess.run([os.environ.get("CC", "cc"), "-O2", "-Wall", "-o", out, src, "-lm"], check=True)
    return out


def usage(names):
    """Які звуки гра запускає разово і які — в циклі: імена в GML. sound_stop / sound_isplaying звук не запускають, а sound_loop —
    лише варіант із циклом; будь-яка інша згадка (choose, змінна) — разовий."""
    text = []
    for pat in ("objects/*.gml", "scripts/*.gml", "rooms/*.json"):
        for p in glob.glob(os.path.join(EXTRACTED, pat)):
            with open(p, encoding="utf-8") as f:
                text.append(f.read())
    with open(os.path.join(TOOLS, "gmlc", "updated.py"), encoding="utf-8") as f:
        text.append(f.read())
    text = "\n".join(text)
    loops = set(re.findall(r"\bsound_loop\s*\(\s*(\w+)", text))
    rest = re.sub(r"\bsound_(?:loop|stop|isplaying)\s*\([^()]*\)", " ", text)
    once = set(re.findall(r"\bsnd\w+", rest))
    return {n: (n in once, n in loops) for n in names}


def wav_info(path):
    """(відліків на канал, частота) — довжина сегмента DirectMusic."""
    with open(path, "rb") as f:
        d = f.read()
    p, ch, rate, n = 12, 0, 0, 0
    while p + 8 <= len(d):
        size = struct.unpack_from("<I", d, p + 4)[0]
        if d[p:p + 4] == b"fmt ":
            ch, rate = struct.unpack_from("<HI", d, p + 10)
        elif d[p:p + 4] == b"data":
            n = min(size, len(d) - p - 8) // 2 // ch
        p += 8 + size + (size & 1)
    return n, rate


def volume_mb(volume, model):
    """Гучність ресурсу, соті децибела. exe — Round(volume · 9600) − 9600 (раннер, 0x48a208); updated — лінійна, AL_GAIN = volume
    (HotlineGL.exe, 0x428260; округлення до сотої децибела)."""
    return round(volume * 9600) - 9600 if model == "exe" else round(2000 * math.log10(volume))


def pack_sfx(tool, out_dir, model):
    """DEVIATION(D-88): типово ефекти — як в Updated (рішення автора 2026-12-20): лінійна гучність, рівень OpenAL, без хорусу й
    фленжера, повторний запуск обриває попередній; --sound exe — модель DirectMusic старого exe (docs/GM7_RUNNER.md, розділ 12)."""
    with open(os.path.join(EXTRACTED, "sounds.json"), encoding="utf-8") as f:
        sounds = json.load(f)
    with open(os.path.join(EXTRACTED, "ids.json"), encoding="utf-8") as f:
        count = len(json.load(f)["sounds"])
    for k, (name, path, volume) in enumerate(overlay_assets.sounds(EXTRACTED)):   # звуки порту (D-87)
        if path:
            sounds.append({"name": name, "index": count + k, "file": path, "volume": volume, "kind": 0, "pan": 0, "effects": 0})
        else:
            print(f"[pack_audio] warning: the port's {name}.wav is missing (extract_all without --wad), locking on has no sound")
    count += len(overlay_assets.SOUNDS)
    use = usage([s["name"] for s in sounds])
    table = [(0, 0, 0)] * count
    lines = []
    for s in sounds:
        path = os.path.join(EXTRACTED, "sounds", s["file"])
        n, rate = wav_info(path)
        mb = volume_mb(s["volume"], model)
        fx = s["effects"] if model == "exe" else 0
        table[s["index"]] = (n, rate, mb)
        once, loop = use[s["name"]]
        if s["kind"] != 0 or s["pan"] != 0:
            sys.exit(f"pack_audio: {s['name']}: kind {s['kind']}, pan {s['pan']} : the model has only ordinary sounds without panning")
        if once or loop:
            lines.append(f"{s['index']} {mb} {fx} {int(once)} {int(loop)} {path}\n")
        else:
            print(f"[pack_audio] {s['name']}: never started by the game, not in the bank")
    lst = os.path.join(out_dir, "sfx.lst")
    with open(lst, "w", encoding="utf-8", newline="\n") as f:
        f.writelines(lines)
    size = int(subprocess.run([tool, "sfx" if model == "exe" else "sfx-updated", lst, os.path.join(out_dir, "sfx.tmp")], check=True, capture_output=True, text=True).stdout)
    os.replace(os.path.join(out_dir, "sfx.tmp"), os.path.join(out_dir, "sfx.bin"))   # не в самому файлі: у теках збірок — жорсткі посилання на нього
    print(f"[pack_audio] bank ({model}): {len(lines)} sounds, {size / 1024:.0f} KB of {SPU_BANK_MAX / 1024:.0f} KB of the SPU2")
    if size > SPU_BANK_MAX:
        sys.exit("pack_audio: the bank does not fit into the SPU2 memory")
    with open(os.path.join(out_dir, "gm_sounds.inc"), "w", encoding="utf-8", newline="\n") as f:
        f.write("/* gm_sounds.inc — АВТОГЕН tools/gmlc/pack_audio.py. НЕ РЕДАГУВАТИ. { відліків, частота, соті дБ } */\n")
        f.writelines(f"{{ {n}, {r}, {m} }},\n" for n, r, m in table)


def pack_song(tool, src, dst):
    if os.path.exists(dst) and os.path.getmtime(dst) >= max(os.path.getmtime(src), os.path.getmtime(tool)):
        return f"{os.path.basename(dst)}: unchanged"
    tmp = dst + ".tmp"
    with open(src, "rb") as f:
        enc = subprocess.run([tool, "song", tmp], stdin=f, capture_output=True, text=True)
    if enc.returncode:
        raise RuntimeError(f"{src}: hm_audio {enc.returncode} {enc.stderr}")
    os.replace(tmp, dst)
    blocks, samples, vol = map(int, enc.stdout.split())
    return f"{os.path.basename(dst)}: {samples / 44100:.1f} s, {blocks / 1024:.1f} MB, vol100 {vol}{' ' + enc.stderr.strip() if enc.stderr else ''}"


def pack_music(tool, music_dir, out_dir, jobs):
    oggs = sorted(glob.glob(os.path.join(music_dir, "*.ogg")))
    if not oggs:
        print(f"[pack_audio] warning: no {music_dir}/*.ogg, the game will have no music (copy *.ogg from the Steam folder)")
        return
    dst = os.path.join(out_dir, "music")
    os.makedirs(dst, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
        for line in ex.map(lambda p: pack_song(tool, p, os.path.join(dst, os.path.splitext(os.path.basename(p))[0] + ".hms")), oggs):
            print("[pack_audio]", line)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-o", default=os.path.join(ROOT, "build", "game"))
    ap.add_argument("--music", default=os.path.join(ROOT, "raw_dump", "music"))
    ap.add_argument("--sound", choices=("updated", "exe"), default="updated", help="model of the sound effects (D-88)")
    ap.add_argument("--no-music", action="store_true")
    ap.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    a = ap.parse_args()
    os.makedirs(a.o, exist_ok=True)
    tool = build_tool()
    pack_sfx(tool, a.o, a.sound)
    if not a.no_music:
        pack_music(tool, a.music, a.o, a.jobs)


if __name__ == "__main__":
    main()
