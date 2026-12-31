# Structure and code rules

## 1. How it works

1. `tools/gm7dec` decrypts `HotlineMiami_Original.exe` (GameMaker 7.0) from the user's copy of the game and extracts the GML, sprites, rooms and sounds → `build/extracted/`.
2. `tools/gmlc` applies the changes of the Updated version (`updated*.py`) and translates GML to C → `build/game/`.
3. `src/gm` is a runtime that behaves like the GameMaker 7.0 runner ([GM7_RUNNER.md](GM7_RUNNER.md)); `src/platform` is the PS2 and the PC.

Game logic is never written by hand in C: a difference is fixed in the runtime or in the transpiler, with a test. There are no game files in the repository; everything derived from the game lives in `build/` and `raw_dump/`, outside git.

## 2. Layout

```text
Makefile (PS2 + nmcheck), Makefile.ps2, Makefile.pc, Makefile.win
docs/                  user/ — player's guide; en/ — English version of the developer documents; images/ — pictures for the README
lang/                  translations: uk.po is complete, the others add to the languages of the Updated port
src/gm/                GM runtime: value, runtime, builtins, draw, vfs, external, sound, path_core, paths, padmap*, objgrid, blobz, alloc_log
src/platform/ps2/      main_ps2, plat_gs, texstore, soft_surf, ram_split, pad_ps2, snd_ps2, mc_save + mc_ps2 (Memory Card), perfctr, sampler; iop/ — the IOP sound module; layout — hot_funcs.txt, cold_runtime.txt, layout_pins.txt
src/platform/snd/      sound logic shared by the IOP and the PC: voices, music buffer, file formats
src/platform/pc/       hm_headless (plat_null), hm_sdl (plat_gl), SPU2 model (audio_pc), input and recordings, debug jumps
src/platform/gssim/    GS simulator for the host (the same plat_gs.c)
tools/gm7dec/          exe decompiler → build/extracted/
tools/gmlc/            parser, type analysis (typeinfer.py) and the GML → C transpiler, runtime data, the updated.py and hud_anchor.py overlays → build/game/
tools/audio/           sound converter (hm_audio.c), win/ — DirectMusic measurements and output capture
tools/scenarios/       scenarios, input recordings, comparison of hashes and frames
tools/perf/            ABAB runs on the console, comparison of assembly and symbols
tools/loc/             translation editor, checks of line width and of the text on screen
tools/builder/         builder for Windows
tools/*.py, *.sh       building, running (PS2Link, PCSX2, Windows, USB), all_rooms, profiling
build/, raw_dump/      outside git: derived files and the copy of the game
```

## 3. Budgets

* **RAM (32 MB):** the heap grows from the bottom, surface tiles have their own region at the top (`ram_split.c`). The smallest gap in 78,000 frames of the author's play is 764 KB (replaying the recording itself takes ≈ 1 MB). The texture pool is 2 MB.
* **VRAM (4 MB):** two CT24 framebuffers take 2 × 1120 KB; the remaining 1856 KB hold render targets, the tile cache and the texture ring. A new permanent texture needs its calculation here.
* **EE stack:** 128 KB; the largest measured peak is **102,192 B in `rmSequence1`** (28,880 free). Less than 16 KB free is the point to enlarge the stack or rework the transpiler, not earlier.
* **Game arguments over PS2Link:** ≤ 256 bytes and ≤ 15 items.

Speed measurements: [PERFORMANCE.md](PERFORMANCE.md), section 1.

## 4. Code rules

* **The source is the game's data.** Constants, timers and formulas come from the GML, the runner or the port's code, never by eye. A deviation is marked `// DEVIATION(D-xx)` and gets a row in [DEVIATIONS.md](DEVIATIONS.md).
* **32-bit `float` only.** The Emotion Engine has no hardware `double`: literals end in `f`, functions are `sinf`, `sqrtf` …, `printf` prints integers. The check is `make -f Makefile.ps2 nmcheck`.
* **Generated files are not edited by hand:** `build/extracted/` and `build/game/` come only from the generators.
* **Hot code** (`runtime.c`, `draw.c`, `plat_gs.c`) is pinned to addresses: read [PERFORMANCE.md](PERFORMANCE.md), section 3, first.
* **GS:** alpha `0x80` = 1.0, while vertex colour `0x80` = "unchanged". DMA buffers are `aligned(16)`, with `FlushCache(0)` before sending. A T8 CLUT (CSM1) needs blocks 8..15 ↔ 16..23 swapped.
* **Before a commit** run `python3 -I tools/run_tests.py`; for behaviour changes also `tools/scenarios/state_hashes.sh` ([TOOLS.md](TOOLS.md), section 2).
