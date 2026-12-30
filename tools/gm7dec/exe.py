"""Рівень exe: заголовок GM7, налаштування гри, вбудована DLL, витягнення та дешифрування потоку."""

import struct
import zlib

from .crypto import decrypt_positional
from .reader import FormatError, Reader

GM_MAGIC = 1234321
GM_VERSION = 700
SETTINGS_VERSION = 702

# Порядок полів налаштувань v702 (узгоджується з розкладом LateralGM для GM7; позначено як
# «перевірено структурно»: розбір має приземлитися точно на ім'я DLL).
SETTINGS_FIELDS_A = [
    "fullscreen", "interpolate", "dont_draw_border", "display_cursor", "scaling",
    "allow_window_resize", "always_on_top", "color_outside_room", "set_resolution",
    "color_depth", "resolution", "frequency", "dont_show_buttons", "use_vsync",
    "let_f4_fullscreen", "let_f1_game_info", "let_esc_end_game", "let_f5_f6_save_load",
    "let_f9_screenshot", "treat_close_as_esc", "game_priority", "freeze_on_lose_focus",
    "load_bar_mode",
]
SETTINGS_FIELDS_B = [
    "image_partially_transparent", "load_image_alpha", "scale_progress_bar",
    "display_errors", "write_to_log", "abort_on_error", "treat_uninitialized_as_0",
    "unknown_tail_0",
]


def find_header(exe: bytes) -> int:
    pat = struct.pack("<ii", GM_MAGIC, GM_VERSION)
    pos = exe.find(pat)
    if pos < 0:
        raise FormatError("GameMaker 7.0 header (1234321, 700) not found")
    return pos


def parse_exe(exe: bytes) -> dict:
    """Повертає словник з налаштуваннями, зсувами та розшифрованим потоком ('stream')."""
    hdr = find_header(exe)
    r = Reader(exe, hdr + 8)
    debug = r.i32()
    r.expect(SETTINGS_VERSION, "settings version")
    settings = {"debug": debug}
    for name in SETTINGS_FIELDS_A:
        settings[name] = r.i32()
    blobs = {}
    if settings["load_bar_mode"] == 2:
        blobs["load_bar_back"] = r.zblob() if r.i32() else None
        blobs["load_bar_front"] = r.zblob() if r.i32() else None
    settings["show_custom_load_image"] = r.i32()
    if settings["show_custom_load_image"]:
        blobs["load_image"] = r.zblob()
    for name in SETTINGS_FIELDS_B:
        settings[name] = r.i32()

    dll_name = r.str()
    if not dll_name.lower().endswith(".dll"):
        raise FormatError(f"settings layout mismatch: expected DLL name, got {dll_name!r}")
    dll_data = r.zblob()

    data_off = r.pos
    zlen = r.u32()
    raw = zlib.decompress(exe[r.pos:r.pos + zlen])
    data_end = r.pos + zlen

    g = Reader(raw)
    garbage1, garbage2 = g.u32(), g.u32()
    g.pos += garbage1 * 4
    seed = g.u32()
    g.pos += garbage2 * 4
    start = g.pos
    stream = decrypt_positional(raw, start, seed)

    return {
        "header_offset": hdr,
        "settings": settings,
        "blobs": blobs,
        "dll_name": dll_name,
        "dll_size": len(dll_data),
        "data_offset": data_off,
        "data_end": data_end,
        "exe_tail_bytes": len(exe) - data_end,
        "raw_size": len(raw),
        "garbage": [garbage1, garbage2],
        "seed": seed,
        "stream_start": start,
        "stream": stream,
    }
