#!/usr/bin/env python3
"""Витягнення всіх канонічних даних з HotlineMiami_Original.exe (GameMaker 7.0).

Використання:
    python3 -I tools/gm7dec/extract_all.py <тека гри зі Steam чи GOG або шлях до exe>
            [-o build/extracted] [--no-images] [--stream] [--wad <HotlineMiami_GL.wad або тека GL>]

Якщо source — тека з HotlineMiami_GL.wad, звірка з WAD-портом (wad_map.json) виконується автоматично.
"""

import argparse
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from gm7dec.exe import parse_exe  # noqa: E402
from gm7dec.export import export_all  # noqa: E402
from gm7dec.sections import parse_stream  # noqa: E402
from gm7dec import editions, steam_icons  # noqa: E402
from gm7dec.wad import LANGUAGES, WadSource, compare, export_font_glyphs, export_lang_fonts, export_masks, export_port_sounds, export_port_sprites, export_saving_icon, parse_localization, port_rooms  # noqa: E402

EXE_NAME = "HotlineMiami_Original.exe"


def resolve_exe(path: str) -> str:
    if os.path.isdir(path):
        cand = os.path.join(path, EXE_NAME)
        if not os.path.isfile(cand):
            sys.exit(f"{EXE_NAME} is not in {path}")
        return cand
    if not os.path.isfile(path):
        sys.exit(f"File not found: {path}")
    return path


def main() -> None:
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source", help="the game's folder (Steam or GOG) or the path to HotlineMiami_Original.exe")
    ap.add_argument("-o", "--out", default=os.path.join(root, "build", "extracted"))
    ap.add_argument("--no-images", action="store_true", help="do not write PNGs of sprites, backgrounds and fonts")
    ap.add_argument("--stream", action="store_true", help="also write the decrypted stream gm7_stream.bin")
    ap.add_argument("--wad", help="HotlineMiami_GL.wad or a folder with unpacked GL/*.bin, the data of the Updated port")
    a = ap.parse_args()

    exe_path = resolve_exe(a.source)
    t0 = time.time()
    with open(exe_path, "rb") as f:
        exe_bytes = f.read()
    info = parse_exe(exe_bytes)
    game = parse_stream(info["stream"])
    edition = editions.normalise(game)
    manifest = export_all(info, game, a.out, exe_path, exe_bytes,
                          images=not a.no_images, write_stream=a.stream)
    c = manifest["counts"]
    print(f"[gm7dec] {exe_path} ({edition} edition) -> {a.out} in {time.time() - t0:.1f} s")
    for k, v in c.items():
        print(f"  {k:12s} {v['used']:5d} / {v['slots']} slots")
    print(f"  stream sha256 {manifest['stream']['sha256']}")

    if not steam_icons.missing():   # значки досягнень, скопійовані з кешу Steam (steam_icons.py --steam)
        print("  Steam achievement icons:", steam_icons.export(os.path.join(a.out, "steam_icons")))
    wad = a.wad
    if not wad and os.path.isdir(a.source) and os.path.isfile(os.path.join(a.source, "HotlineMiami_GL.wad")):
        wad = os.path.join(a.source, "HotlineMiami_GL.wad")
    if wad:
        cmp = compare(game, WadSource(wad))
        with open(os.path.join(a.out, "wad_map.json"), "w", encoding="utf-8", newline="\n") as f:
            json.dump(cmp, f, ensure_ascii=False, indent=1)
        for k in ("objects", "sprites", "rooms"):
            c = cmp[k]
            print(f"  WAD {k:8s} same {c['same']:5d}, different {len(c['differ']):3d}, "
                  f"only in the port {len(c['port_only']):3d}")
        # змінені рівні порту (D-98)
        rooms = port_rooms(game, WadSource(wad))
        with open(os.path.join(a.out, "wad_rooms.json"), "w", encoding="utf-8", newline="\n") as f:
            json.dump(rooms, f)
        print("  WAD changed rooms: " + ", ".join(str(r["index"]) for r in rooms))
        # гліфи кнопок шрифтів порту — для накладки Updated (значки PS у підказках, D-73)
        g = export_font_glyphs(WadSource(wad), os.path.join(a.out, "wad_glyphs"))
        print("  WAD button glyphs: " + ", ".join(f"{k} {len(v)}" for k, v in g.items()))
        print("  WAD port sprites: " + ", ".join(export_port_sprites(WadSource(wad), os.path.join(a.out, "wad_sprites"),
                                                                           os.path.join(a.out, "sprites"))))
        print("  WAD Russell mask: " + "; ".join(export_masks(WadSource(wad), os.path.join(a.out, "wad_sprites"), os.path.join(a.out, "sprites"))))
        print("  WAD save animation: frames", export_saving_icon(WadSource(wad), os.path.join(a.out, "wad_sprites")))
        print("  WAD port sounds: " + ", ".join(export_port_sounds(WadSource(wad), os.path.join(a.out, "wad_sounds"))))
        # англійські рядки порту — для текстів Updated (підказки зі значками кнопок, D-73)
        loc = parse_localization(WadSource(wad).read("hotline_localization.bin"))
        editions.normalise_lines(loc)
        with open(os.path.join(a.out, "wad_strings_en.json"), "w", encoding="utf-8", newline="\n") as f:
            json.dump({str(k): v for k, v in sorted(loc["English"].items())}, f, ensure_ascii=False, indent=0)
        # решта мов порту і їхні шрифти (R8.9)
        with open(os.path.join(a.out, "wad_lang.json"), "w", encoding="utf-8", newline="\n") as f:
            json.dump({LANGUAGES[n]: {str(k): v for k, v in sorted(t.items())} for n, t in loc.items()}, f, ensure_ascii=False)
        fonts = export_lang_fonts(WadSource(wad), os.path.join(a.out, "wad_fonts"), sorted({x["name"] for x in game["fonts"] if x} | {"fntFeatsBig"}))   # fntFeatsBig — лише в порту (pack_lang.py: INSTEAD)
        print(f"  WAD localisation: {', '.join(LANGUAGES[n] for n in loc)}; English lines {len(loc['English'])}, fonts {len(fonts)}")


if __name__ == "__main__":
    main()
