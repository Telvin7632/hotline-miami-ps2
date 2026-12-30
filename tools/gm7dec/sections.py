"""Повний послідовний розбір розшифрованого потоку GameMaker 7.0.

Порядок розділів і версії записів (встановлено на HotlineMiami_Original.exe):
    header      : unknown0:i32, game_id:i32, guid[16]
    extensions  : ver 700, count (у HM = 0)
    sounds      : ver 400, слоти -> запис ver 600
    sprites     : ver 400, слоти -> запис ver 542, кадри ver 540
    backgrounds : ver 400, слоти -> запис ver 543, зображення ver 540
    paths       : ver 420, слоти (у HM усі порожні)
    scripts     : ver 400, слоти -> ver 400, zlib + підстановка seed 12345
    fonts       : ver 540, слоти -> ver 540
    timelines   : ver 500, слоти -> ver 500
    objects     : ver 400, слоти -> ver 430, події (11 типів), дії ver 440
    rooms       : ver 420, слоти -> ver 541
    trailer     : last_instance_id, last_tile_id, included files (ver 620),
                  game information (ver 600), library init code (ver 500),
                  room order (ver 700), далі — випадкові байти-заповнювач
"""

from .crypto import decode_script_body
from .names import EVENT_TYPES
from .reader import TEXT_ENCODING, FormatError, Reader


def _slots(r: Reader, version: int, what: str, parse_one):
    r.expect(version, f"{what} section version")
    n = r.i32()
    out = []
    for idx in range(n):
        if r.i32() == 0:
            out.append(None)
            continue
        name = r.str()
        try:
            item = parse_one(r, name)
        except FormatError as e:
            raise FormatError(f"{what}[{idx}] {name}: {e}") from e
        item["index"] = idx
        item["name"] = name
        out.append(item)
    return out


def _image(r: Reader) -> dict:
    r.expect(540, "image version")
    flag = r.i32()
    w, h = r.i32(), r.i32()
    pixels = r.zblob() if (w and h) else b""
    if pixels and len(pixels) != w * h * 4:
        raise FormatError(f"image size mismatch {w}x{h} vs {len(pixels)} bytes")
    return {"flag": flag, "w": w, "h": h, "pixels": pixels}


def _sound(r: Reader, name: str) -> dict:
    r.expect(600, "sound version")
    kind = r.i32()
    ext = r.str()
    filename = r.str()
    has = r.i32()
    data = r.zblob() if has else b""
    effects = r.i32()
    volume = r.f64()
    pan = r.f64()
    preload = r.i32()
    return {"kind": kind, "extension": ext, "filename": filename, "data": data,
            "effects": effects, "volume": volume, "pan": pan, "preload": preload}


def _sprite(r: Reader, name: str) -> dict:
    r.expect(542, "sprite version")
    w, h, bl, br, bb, bt = r.ints(6)
    transparent, smooth, preload, bbox_mode, precise, xo, yo, nf = r.ints(8)
    frames = [_image(r) for _ in range(nf)]
    return {"width": w, "height": h,
            "bbox_left": bl, "bbox_right": br, "bbox_top": bt, "bbox_bottom": bb,
            "transparent": transparent, "smooth_edges": smooth, "preload": preload,
            "bbox_mode": bbox_mode, "precise": precise, "xorig": xo, "yorig": yo,
            "frames": frames}


def _background(r: Reader, name: str) -> dict:
    r.expect(543, "background version")
    w, h, transparent, smooth, preload, unknown = r.ints(6)
    img = _image(r)
    return {"width": w, "height": h, "transparent": transparent, "smooth_edges": smooth,
            "preload": preload, "unknown_flag": unknown, "image": img}


def _path(r: Reader, name: str) -> dict:
    raise FormatError("paths are not present in Hotline Miami; format not implemented")


def _script(r: Reader, name: str) -> dict:
    r.expect(400, "script version")
    raw = r.zblob()
    code = decode_script_body(raw)
    return {"code": code.decode(TEXT_ENCODING, errors="replace")}


def _font(r: Reader, name: str) -> dict:
    r.expect(540, "font version")
    font_name = r.str()
    size, bold, italic, first, last = r.ints(5)
    glyphs = r.ints(256 * 6)
    tw, th = r.i32(), r.i32()
    alpha = r.zblob()
    return {"font_name": font_name, "size": size, "bold": bold, "italic": italic,
            "range_first": first, "range_last": last,
            "glyphs": [glyphs[i * 6:(i + 1) * 6] for i in range(256)],
            "texture_width": tw, "texture_height": th, "texture_alpha": alpha}


def _action(r: Reader) -> dict:
    r.expect(440, "action version")
    lib, aid, kind, may_be_relative, is_question, applies_to_something, exe_type = r.ints(7)
    fn_name = r.str()
    fn_code = r.str()
    argc = r.i32()
    ntypes = r.i32()
    arg_types = r.ints(ntypes)
    applies_to = r.i32()
    relative = r.i32()
    nargs = r.i32()
    args = [r.str() for _ in range(nargs)]
    negate = r.i32()
    return {"lib": lib, "id": aid, "kind": kind, "may_be_relative": may_be_relative,
            "is_question": is_question, "applies_to_something": applies_to_something,
            "exe_type": exe_type, "fn_name": fn_name, "fn_code": fn_code,
            "argc": argc, "arg_types": arg_types[:argc], "applies_to": applies_to,
            "relative": relative, "args": args[:argc], "negate": negate}


def _action_list(r: Reader) -> list:
    r.expect(400, "action list version")
    n = r.i32()
    return [_action(r) for _ in range(n)]


def _timeline(r: Reader, name: str) -> dict:
    r.expect(500, "timeline version")
    n = r.i32()
    moments = []
    for _ in range(n):
        pos = r.i32()
        moments.append({"position": pos, "actions": _action_list(r)})
    return {"moments": moments}


def _object(r: Reader, name: str) -> dict:
    r.expect(430, "object version")
    sprite, solid, visible, depth, persistent, parent, mask, max_event = r.ints(8)
    if max_event != len(EVENT_TYPES) - 1:
        raise FormatError(f"unexpected event type count {max_event + 1}")
    events = []
    for etype in range(max_event + 1):
        while True:
            num = r.i32()
            if num == -1:
                break
            events.append({"type": etype, "number": num, "actions": _action_list(r)})
    return {"sprite": sprite, "solid": solid, "visible": visible, "depth": depth,
            "persistent": persistent, "parent": parent, "mask": mask, "events": events}


ROOM_BG_FIELDS = ["visible", "foreground", "background", "x", "y", "htiled", "vtiled",
                  "hspeed", "vspeed", "stretch"]
ROOM_VIEW_FIELDS = ["visible", "xview", "yview", "wview", "hview", "xport", "yport",
                    "wport", "hport", "hborder", "vborder", "hspeed", "vspeed", "follow"]
TILE_FIELDS = ["x", "y", "background", "tile_x", "tile_y", "width", "height", "depth", "id"]


def _room(r: Reader, name: str) -> dict:
    r.expect(541, "room version")
    caption = r.str()
    w, h, speed, persistent, color, draw_color = r.ints(6)
    creation_code = r.str()
    nb = r.i32()
    bgs = [dict(zip(ROOM_BG_FIELDS, r.ints(10))) for _ in range(nb)]
    views_enabled = r.i32()
    nv = r.i32()
    views = [dict(zip(ROOM_VIEW_FIELDS, r.ints(14))) for _ in range(nv)]
    ni = r.i32()
    instances = []
    for _ in range(ni):
        x, y, obj, iid = r.ints(4)
        instances.append({"x": x, "y": y, "object": obj, "id": iid, "creation_code": r.str()})
    nt = r.i32()
    tiles = [dict(zip(TILE_FIELDS, r.ints(9))) for _ in range(nt)]
    return {"caption": caption, "width": w, "height": h, "speed": speed,
            "persistent": persistent, "color": color, "draw_background_color": draw_color,
            "creation_code": creation_code, "backgrounds": bgs, "views_enabled": views_enabled,
            "views": views, "instances": instances, "tiles": tiles}


def parse_stream(stream: bytes) -> dict:
    r = Reader(stream)
    offsets = {}
    unknown0 = r.i32()
    game_id = r.i32()
    guid = stream[r.pos:r.pos + 16].hex()
    r.pos += 16

    offsets["extensions"] = r.pos
    r.expect(700, "extensions version")
    if r.i32() != 0:
        raise FormatError("extensions present: not implemented")

    sections = [
        ("sounds", 400, _sound), ("sprites", 400, _sprite),
        ("backgrounds", 400, _background), ("paths", 420, _path),
        ("scripts", 400, _script), ("fonts", 540, _font),
        ("timelines", 500, _timeline), ("objects", 400, _object),
        ("rooms", 420, _room),
    ]
    out = {"unknown0": unknown0, "game_id": game_id, "guid": guid}
    for key, ver, fn in sections:
        offsets[key] = r.pos
        out[key] = _slots(r, ver, key, fn)

    offsets["trailer"] = r.pos
    out["last_instance_id"] = r.i32()
    out["last_tile_id"] = r.i32()
    r.expect(620, "included files version")
    if r.i32() != 0:
        raise FormatError("included files present: not implemented")
    r.expect(600, "game information version")
    gi = {"background_color": r.i32(), "separate_window": r.i32(), "caption": r.str()}
    for k in ("left", "top", "width", "height", "show_border", "allow_resize",
              "stay_on_top", "freeze_game"):
        gi[k] = r.i32()
    gi["rtf"] = r.zblob().decode(TEXT_ENCODING, errors="replace")
    out["game_information"] = gi
    r.expect(500, "library init code version")
    out["library_init_code"] = [r.str() for _ in range(r.i32())]
    r.expect(700, "room order version")
    out["room_order"] = r.ints(r.i32())
    offsets["end"] = r.pos
    out["padding_bytes"] = len(stream) - r.pos
    out["offsets"] = offsets
    return out
