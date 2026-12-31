# Будова й правила коду

## 1. Як це працює

1. `tools/gm7dec` розшифровує `HotlineMiami_Original.exe` (GameMaker 7.0) з копії гри користувача й дістає GML, спрайти, кімнати та звуки → `build/extracted/`.
2. `tools/gmlc` накладає зміни версії Updated (`updated*.py`) і переводить GML у C → `build/game/`.
3. `src/gm` — рантайм, що поводиться як раннер GameMaker 7.0 ([GM7_RUNNER.md](GM7_RUNNER.md)); `src/platform` — PS2 і ПК.

Логіка гри на C вручну не пишеться: розбіжність виправляється в рантаймі або транспіляторі, з тестом. Файлів гри в репозиторії немає — усе похідне лежить у `build/` і `raw_dump/`, поза git.

## 2. Структура

```text
Makefile (PS2 + nmcheck), Makefile.ps2, Makefile.pc, Makefile.win
docs/                  user/ — посібник гравця; en/ — англійська версія документів розробника; images/ — картинки README
lang/                  переклади: uk.po — повний, решта — доповнення до мов порту Updated
src/gm/                рантайм GM: value, runtime, builtins, draw, vfs, external, sound, path_core, paths, padmap*, objgrid, blobz, alloc_log
src/platform/ps2/      main_ps2, plat_gs, texstore, soft_surf, ram_split, pad_ps2, snd_ps2, mc_save + mc_ps2 (Memory Card), perfctr, sampler; iop/ — модуль IOP зі звуком; розклад — hot_funcs.txt, cold_runtime.txt, layout_pins.txt
src/platform/snd/      логіка звуку, спільна для IOP і ПК: голоси, буфер музики, формати файлів
src/platform/pc/       hm_headless (plat_null), hm_sdl (plat_gl), модель SPU2 (audio_pc), ввід і записи, налагоджувальні переходи
src/platform/gssim/    симулятор GS для хоста (той самий plat_gs.c)
tools/gm7dec/          декомпілятор exe → build/extracted/
tools/gmlc/            парсер, аналіз типів (typeinfer.py) і транспілятор GML → C, дані рантайму, накладки updated.py і hud_anchor.py → build/game/
tools/audio/           конвертер звуку (hm_audio.c), win/ — виміри DirectMusic і запис виходу
tools/scenarios/       сценарії, записи вводу, звірка хешів і кадрів
tools/perf/            ABAB на консолі, порівняння асемблера й символів
tools/loc/             редактор перекладу, перевірка ширини рядків і написів на екрані
tools/builder/         збирач для Windows
tools/*.py, *.sh       збірка, запуск (PS2Link, PCSX2, Windows, USB), all_rooms, профіль
build/, raw_dump/      поза git: похідне й копія гри
```

## 3. Бюджети

* **RAM (32 МБ):** купа росте знизу, тайли поверхонь — окремою областю згори (`ram_split.c`). Найменший проміжок за 78 000 кадрів гри автора — 764 КБ (відтворення запису саме займає ≈ 1 МБ). Пул текстур — 2 МБ.
* **VRAM (4 МБ):** два фреймбуфери CT24 — 2 × 1120 КБ, решта 1856 КБ — рендер-цілі, кеш тайлів і кільце текстур. Нова постійна текстура — з розрахунком тут.
* **Стек EE:** 128 КБ; найбільший виміряний пік — **102 192 Б у `rmSequence1`** (вільно 28 880). Менше 16 КБ вільних — привід збільшити стек або переробити транспілятор, не раніше.
* **Аргументи гри через PS2Link:** ≤ 256 байтів і ≤ 15 штук.

Виміри швидкості — [PERFORMANCE.md](PERFORMANCE.md), розділ 1.

## 4. Правила коду

* **Джерело — дані гри.** Константи, таймери й формули беруться з GML, раннера чи коду порту, а не «на око». Відхилення — `// DEVIATION(D-xx)` і рядок у [DEVIATIONS.md](DEVIATIONS.md).
* **Лише 32-бітний `float`.** Emotion Engine не має апаратного `double`: літерали з `f`, функції `sinf`, `sqrtf` …, у `printf` — цілі числа. Перевірка — `make -f Makefile.ps2 nmcheck`.
* **Згенероване не правиться руками:** `build/extracted/` і `build/game/` — лише генераторами.
* **Гарячий код** (`runtime.c`, `draw.c`, `plat_gs.c`) закріплено за адресами: спершу [PERFORMANCE.md](PERFORMANCE.md), розділ 3.
* **GS:** альфа `0x80` = 1.0, а колір вершини `0x80` = «без зміни». Буфери DMA — `aligned(16)`, перед відправленням — `FlushCache(0)`. CLUT T8 (CSM1) — з перестановкою блоків 8..15 ↔ 16..23.
* **Перед комітом** — `python3 -I tools/run_tests.py`; для змін поведінки ще `tools/scenarios/state_hashes.sh` ([TOOLS.md](TOOLS.md), розділ 2).
