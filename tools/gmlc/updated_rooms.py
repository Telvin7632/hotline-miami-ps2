"""Рівні, змінені в порту (D-98). DEVIATION(D-98): база — GM-exe, а гра йде з правками Updated (рішення автора 2026-12-22).

Склад — build/extracted/wad_rooms.json (gm7dec/wad.py: port_rooms, з копії гри). Код створення інстансів порт тримає не в таблиці, а в
програмі (HotlineGL.exe 0x7140c0): 2284 коди збігаються з exe, відмінні — лише CODE нижче. Рантайм (runtime.c: gm_room_def) бере ці рівні
в розкладці PS; записи вводу до версії 15 і розкладка exe — рівні exe, тому обидва описи лежать поруч.
"""

import json
import os

CODE = {   # (кімната, id інстанса) → код створення
    (21, 102520): "depth=1", (21, 102521): "depth=1",            # rmHouse1Downstairs: дві лампи — під рештою меблів (0x70f750)
    (23, 118691): "image_index=26\nimage_angle=90",              # rmAlley: маска Рассела (0x70e850)
}


def add_code(rooms: list) -> None:
    """codegen_c: коди CODE — ще один інстанс кімнати, щоб функція gmi_<кімната>_<id> з'явилась; самі рівні exe не міняються."""
    for (i, n), c in CODE.items():
        rm = [r for r in rooms if r["index"] == i][0]
        rm["instances"] = rm["instances"] + [{"id": n, "creation_code": c}]


def build(extracted, room_defs):
    """Кімнати з правками порту — build/extracted/wad_rooms.json (gm7dec/wad.py: port_rooms). Код створення — той, що в exe в інстанса з тим
    самим id. Плитки порт лише додавав: нові — після плиток exe, у тому самому масиві (кімната exe бере його без хвоста)."""
    p = os.path.join(extracted, "wad_rooms.json")
    if not os.path.exists(p):
        return []
    with open(p, encoding="utf-8") as f:
        rows = {w["index"]: w for w in json.load(f)}
    for i in sorted({i for i, _ in CODE} - set(rows)):   # змінено лише код створення
        e = room_defs[i]
        rows[i] = {"index": i, "width": e["width"], "height": e["height"], "tiles": None,
                   "instances": [[x["id"], x["object"], x["x"], x["y"]] for x in e["instances"]]}
    out = []
    for w in rows.values():
        e = room_defs[w["index"]]
        code = {i["id"]: i["creation_code"] for i in e["instances"]}
        code.update({n: c for (i, n), c in CODE.items() if i == w["index"]})
        rm = dict(e, index=w["index"], width=w["width"], height=w["height"],
                  instances=[{"id": n, "object": o, "x": x, "y": y, "creation_code": code.get(n, "")} for n, o, x, y in w["instances"]])
        if w["tiles"] is not None:   # інакше — ті самі
            keys = ("x", "y", "background", "tile_x", "tile_y", "width", "height", "depth")
            ids, nxt = {}, max((t["id"] for t in e["tiles"]), default=0) + 1
            for t in e["tiles"]:
                ids.setdefault(tuple(t[k] for k in keys), []).append(t["id"])
            rm["tiles"], extra = [], []
            for k, t in enumerate(w["tiles"]):
                have = ids.get(tuple(t))
                if have:
                    rm["tiles"].append(dict(zip(keys, t), id=have.pop(0)))
                    continue
                # нова плитка — у кінець спільного масиву; порядок важить, лише якщо її перекриває пізніша тієї ж глибини
                x, y, _, _, _, tw, th, d = t
                assert not any(o[7] == d and o[0] < x + tw and x < o[0] + o[5] and o[1] < y + th and y < o[1] + o[6] for o in w["tiles"][k + 1:])
                extra.append(dict(zip(keys, t), id=nxt + len(extra)))
            assert [t["id"] for t in rm["tiles"]] == [t["id"] for t in e["tiles"]], "порт прибрав або переставив плитки"
            rm["tiles"] += extra
        out.append(rm)
    return out
