# Формат `HotlineMiami_Original.exe` (GameMaker 7.0)

Повністю розібрано `tools/gm7dec` (2026-11-08), закріплено тестами `tools/gm7dec/tests`. Семантика самого раннера — [GM7_RUNNER.md](GM7_RUNNER.md).

**Рівень exe** (`tools/gm7dec/exe.py`):
* Заголовок `(1234321, 700)` за зсувом `0x1E3660` → `debug`, налаштування версії 702 (23 поля, опційне зображення завантаження як zlib-блок, ще 8 полів; серед них `interpolate=0`, `treat_uninitialized_as_0=0`), ім'я DLL `D3DX8.dll` + zlib-DLL.
* Ігрові дані: `u32 довжина` + zlib (з `0x234E9F`, 18 354 296 Б) → 21 263 138 Б.

**Зовнішнє шифрування** (`crypto.py`):
* Усередині розпакованого блока: `garbage1:u32, garbage2:u32`, `garbage1×4` Б, **`seed:u32` (= 7907)**, `garbage2×4` Б, далі шифротекст з `0x5028`.
* Таблиця перестановки генерується з seed стандартним алгоритмом GM 6/7: `a = 6 + seed%250`, `b = seed/250`, 10 000 обмінів `j = (i·a+b)%254+1`.
* Дешифрування: `plain[k] = (rev[enc[k]] − k) & 0xFF`, де `k` — абсолютний зсув (SHA-256 `958d2ec2…a383a`).

**Скрипти:** zlib-блок, тіло під підстановкою тієї ж таблиці з **фіксованим seed 12345** (`enc = table[plain]`): 4 байти довжини + код.

**Розділи розшифрованого потоку** (зсуви в потоці):

| Розділ | Зсув | Версія розділу / запису | Слотів / використано |
|---|---|---|---|
| Заголовок (`unknown0`, `game_id`, GUID 16 Б) | 0 | — | — |
| Extensions | 24 | 700 | 0 |
| Sounds | 32 | 400 / 600 (дані — zlib) | 71 / 67 |
| Sprites | 10 484 074 | 400 / 542, кадри 540 (BGRA, zlib) | 1475 / 1425 |
| Backgrounds | 15 433 031 | 400 / 543, зображення 540 | 5 / 4 |
| Paths | 15 509 420 | 420 | 1 / 0 |
| Scripts | 15 509 432 | 400 / 400 | 844 / 405 |
| Fonts | 15 657 192 | 540 / 540 | 32 / 24 |
| Timelines | 15 940 069 | 500 / 500 | 2 / 2 (порожні) |
| Objects | 15 940 127 | 400 / 430, дії 440 | 869 / 848 |
| Rooms | 17 281 414 | 420 / 541 | 169 / 152 |
| Хвіст | 21 225 346 | `last_instance_id`, `last_tile_id`, included files (620), Game Information (600), library init (500), room order (700) | — |

Після порядку кімнат — 11 728 Б випадкового заповнювача.

**Записи:**
* Об'єкт: `ver=430, sprite, solid, visible, depth, persistent, parent, mask, max_event=10`, далі для 11 типів подій список `(number, list_ver=400, count, actions…)`, що закінчується `-1`.
* Дія: `ver=440, lib, id, kind, may_be_relative, is_question, applies_to_something, exe_type, fn_name, fn_code, argc, n_types, types[], applies_to, relative, n_args, args[], not`. Код — у `args[0]` для `kind=7`, відкритим текстом. D&D-дії в HM — `action_execute_script` (індекс скрипта) та `action_if_variable` (керує наступною дією).
* Спрайт: `ver=542, w, h, bbox_left, bbox_right, bbox_bottom, bbox_top, transparent, smooth, preload, bbox_mode, precise, xorig, yorig, n_frames`; кадр: `540, flag, w, h, zlib(BGRA, рядки зверху вниз)`. Прозорість уже застосована (альфа бінарна, 0/255). Маска: `precise=1` → пікселі з `alpha>0`; `precise=0` → прямокутник bbox.
* Кімната: `ver=541, caption, w, h, speed, persistent, color, draw_color, creation_code`, 8 фонів × 10 полів, `views_enabled`, 8 views × 14 полів, інстанси `(x, y, object, id, creation_code)`, тайли `(x, y, bg, tile_x, tile_y, w, h, depth, id)`.

**Видання гри** (`editions.py`, 2027-01-02). SHA-256 вище — для Steam. У GOG інші exe і WAD, але дані ті самі, крім такого:
* `objTitle` Create: у GOG рядок `global.steamon=0` діє, у Steam він у коментарі;
* порядок кімнат: `rmEnableSteam` у Steam перша, у GOG — 144-та;
* WAD: немає японської (рядків і шрифтів `*_JP`) і рядків від 1892, два описи досягнень (1808, 1832) інші.

Екстрактор зводить це до Steam: згенерований код гри з обох копій однаковий байт у байт. Невідоме видання — помилка.
