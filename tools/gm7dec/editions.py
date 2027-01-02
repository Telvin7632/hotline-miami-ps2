"""Видання гри: Steam і GOG.

Проєкт (накладки, номери кімнат, переклади) написано за даними Steam. У виданні GOG — та сама гра, але exe зібрано без Steam, а
HotlineMiami_GL.wad старіший. Звірено всі дані обох копій; різниться лише ось що:
  * objTitle Create: у GOG рядок global.steamon=0 діє, у Steam він у коментарі;
  * порядок кімнат: rmEnableSteam у Steam перша, у GOG — серед невживаних;
  * WAD: немає японської (рядків і шрифтів *_JP), немає рядків від 1892 (порт їх малює лише в меню Steam), описи двох досягнень кажуть
    «brick», а не «weapon».
normalise() і normalise_lines() зводять дані GOG до Steam, тож далі код один.
"""

STEAM, GOG = "Steam", "GOG"
ROOM = "rmEnableSteam"
LINE = "global.steamon=0"

# Описи досягнень: англійською — словами Steam (ключі перекладів), іншими мовами — наші: рядків гри в репозиторії немає
_TWO, _THREE = 1808, 1832
LINES = {
    "English": {_TWO: "Hit two enemies with the same weapon in one throw",
                _THREE: "Hit three or more enemies with the same weapon in one throw"},
    "French": {_TWO: "Touchez deux ennemis d'un seul lancer", _THREE: "Touchez trois ennemis ou plus d'un seul lancer"},
    "Brazilian": {_TWO: "Acerte dois inimigos com um só arremesso", _THREE: "Acerte três ou mais inimigos com um só arremesso"},
    "Spanish": {_TWO: "Alcanza a dos enemigos con un solo lanzamiento", _THREE: "Alcanza a tres enemigos o más con un solo lanzamiento"},
    "Russian": {_TWO: "Порази двух врагов одним броском", _THREE: "Порази трех или более врагов одним броском"},
    "German": {_TWO: "Triff zwei Gegner mit einem Wurf", _THREE: "Triff drei oder mehr Gegner mit einem Wurf"},
    "Polish": {_TWO: "Traf dwóch przeciwników jednym rzutem", _THREE: "Traf co najmniej trzech przeciwników jednym rzutem"},
}


class EditionError(Exception):
    pass


def normalise(game: dict) -> str:
    """Дані exe (sections.parse_stream) — на місці до вигляду Steam; повертає видання"""
    rooms = {r["name"]: r["index"] for r in game["rooms"] if r}
    first = rooms.get(ROOM)
    if first is None:
        raise EditionError(f"unknown edition of the game: no room {ROOM}")
    title = next((o for o in game["objects"] if o and o["name"] == "objTitle"), None)
    acts = [a for e in (title["events"] if title else ()) if (e["type"], e["number"]) == (0, 0) for a in e["actions"]]
    hits = [(a, k) for a in acts for k, s in enumerate(a["args"]) if any(x.strip() == LINE for x in s.split("\n"))]
    order = game["room_order"]
    if order[0] == first and not hits:
        return STEAM
    if order[0] == first or order.count(first) != 1 or len(hits) != 1:
        raise EditionError(f"unknown edition of the game: {ROOM} at {order.index(first) if first in order else None}, {LINE} {len(hits)} times")
    a, k = hits[0]
    a["args"][k] = "\n".join(x.replace(LINE, "//" + LINE) if x.strip() == LINE else x for x in a["args"][k].split("\n"))
    order.remove(first)
    order.insert(0, first)
    return GOG


def normalise_lines(loc: dict) -> bool:
    """Рядки порту {мова: {номер: текст}} (wad.parse_localization): описи двох досягнень, якщо вони старі; True — замінено"""
    if "brick" not in loc["English"].get(_TWO, ""):
        return False
    for lang, t in LINES.items():
        if lang in loc:
            loc[lang].update(t)
    return True
