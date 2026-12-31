# Performance on the PS2

Where the game stands, how to measure, why the code is pinned to addresses and what has already been tried. The scripts are in [tools/perf](../../tools/perf/README.md).

## 1. Where the game stands

Over 16,092 seconds of play on the console the average is 59.1 fps; 91.8 % of the seconds have at least 58, 1 % are below 50, mostly when entering rooms. The budget of a frame is 16.7 ms.

| Scene (console, `DEBUG=1`) | fps | EE work per frame, ms |
|---|---|---|
| Disco, a fight on the dance floor (`rmHouse3Basement`), the heaviest, 240p | 59.2 | 12.5, longest frame 21.8 |
| the same, 480i | 58.9 | 12.6 |
| the same without log lines | 59.8 (the limit is 59.94) | — |
| A fight in `rmHouse4Right` | 59.9 | 10.0, longest frame 15.8 |
| A fight in the metro | 58.7 | 7.6 |
| The Overdose fight | 59.6 | 8.2 |
| Credits | 59.3–60 | 13.8–17.8 |

**Long frames that remain:** a restart after death in `rmHouse4Right` is one frame of 89–92 ms, entering a floor takes 231 ms, leaving the pause in the largest rooms 288–402 ms. The level's surfaces are put together again there, and the time goes into memory, not into computing.

**What gave the gain:**

| Technique | Where | Before → after |
|---|---|---|
| Typed code: an analysis of the whole program proves that a value is never a string, and it lives in an FPU register instead of a `GMValue` (411 of 475 instance variables, more than 94 % of the operations) | `typeinfer.py`, `gm_typed.h` | 22.52 → 20.07 ms |
| A merged sprite path: at once a 64-byte record of GIF words in the scratchpad instead of four intermediate forms | `plat_gs.c: sprite_fast, fq_flush` | 20.13 → 13.99 ms |
| A cos table for 256 angles and compact colour blending | `runtime.c: gm_dcos`, `draw.c: gmn_merge_color` | 13.99 → 12.67 ms |
| Changing the blending and the texture inside a GS packet, without sending a new one | `plat_gs.c: pend_blend_keep, quad_newtex` | 23.38 → 20.46 ms |
| The frame pipeline (D-92): the EE does not wait for the previous frame to be shown | `plat_gs.c: pace_next` | 56.9 → 59.2 fps |
| Copying the floor in runs of 16 texels | `soft_surf.c: rect_blit` | restart 192.7 → 104.1 ms |
| The snapshot of the floor under the pause is drawn back tile by tile | `soft_surf.c: ss_snap_draw_same` | 1631 → 402 ms |
| Credits: smaller surfaces and integers on MMI (D-93) | `soft_fx.c` | ≈ 2 s → 13.8–15.8 ms |

The first four rows are the fight on the dance floor. There 151 tiles change colour on every frame and draw three sprites with different textures, and the time went not into computing but into misses of the instruction cache: the chain for one tile took ≈ 21 KB of code, and the cache has 16. So it helped to execute less code, not to rearrange it.

**Memory under pressure.** When surface tiles run short, the least recently used ones are compressed without loss in place (`ss_pack_cold`); if the reserve is below 1536 KB, those that nobody touched for 120 frames. With 4500 KB taken away artificially the fight runs at 58.9 fps without a single failure.

**What else would be possible:** tiles and text through the merged path (an estimate of 0.5–0.9 ms), `pref` of the next instance (0.1–0.3), vertices on VU1 (up to 0.3). It is not needed for 60 fps.

## 2. How to measure

1. **Only the console.** PCSX2 does not model the caches and GS time, `hm_gssim` has no time at all.
2. **A live scenario** is a recording of real play, not a player standing still. Use the same room, screen mode and `--seed`.
3. **ABAB**, not a single run: `tools/perf/abab.sh TAG A.elf B.elf` (Overdose, metro, `rmHouse4Right`; ≈ 40 min), the summary is `abcmp.py TAG`. The noise is ±0.02 ms with an unchanged layout.
4. **The reference** is an ELF built from HEAD; a new one after every commit.
5. The `--opt-off` switch (the same ELF) is handy, but the "off" path of a new ELF can be slower than the old code, so also compare with the ELF of the previous commit.
6. **The result is the same:** the state hashes of the runs = the hashes of the recording (`tools/shash_diff.py`), 21 frames of `gssim_shots.sh` byte for byte, for DMA also `--late`.
7. Look at `ee_avg` and the phases (`--slow`, `--prof`), not only at fps: near the vsync limit the same work gives now 40, now 60.

**An exact replay of a recording** needs the same build that made it: the console repeats the game frame by frame. A newer build will do while it gives the same hashes. To measure a change on an old recording, apply it as a patch to that same commit.

**A short recording** has only the needed fragment, starting from the menu. To measure: `tools/perf/replay.sh A.elf B.elf` (`ee_avg`, fps and matching hashes, ≈ 80 s per run; another recording is set by the variables `REC`, `FF`, `F0`, `F1`); three fights with one run each: `tools/perf/fights.sh A.elf B.elf`. A recording restores the screen mode in which it was made.

**The picture on the console:** `--vshots F0-F1/STEP:prefix` on the same recording with both builds; the frames are compared byte for byte. This also shows the rounding difference of the EE's FPU, which `hm_gssim` does not model.

**The picture without the GS simulator:** `tools/perf/drawcmp.py OLD_TREE` adds every draw call (arguments and vertices) to a hash; all rooms and recordings in ≈ 50 s. It is suitable when the platform code has not changed; if it has, use `tools/perf/scenecmp.py OLD_hm_gssim`.

**Missed vsyncs:** `python3 -I tools/perf/pipe_log.py LOG [F0 F1]` gives fps, the misses and the numbers of the frames where they happened. The log itself costs up to one vsync in 60 frames, so 59–59.6 fps in measurements is a full 60.

**The speed of a release build.** A release prints nothing, so it has to be measured in `DEBUG`: `--quiet F0-F1` (multiples of 60) is a window without the log, with one `[ps2] quiet` line at the end; `EE_CC="mips64r5900el-ps2-elf-gcc -DHM_NO_PROF"` gives the drawing code of a release.

**Profiling** (`DEBUG=1`):

| Key | What it gives |
|---|---|
| `--prof` | µs per GML event and script, phases of the frame |
| `--slow 16600` | the breakdown of every longer frame (with `--prof`, the profile of exactly this frame) |
| `--sample F0-F1` [`--sample-hz N`] | sampling; the summary is `python3 -I tools/ps2_prof.py LOG ELF --top 40 [--lines all]` |
| `--sample-ev OBJECT,TYPE` | only one event (8 is Draw) |
| `--pcr 6,6`, `--prof-pcr 1` | misses of the I- and D-cache (the D counter also counts uncached reads) |
| `--gsprof` | GS time by category (the frame is serialised) |
| `--px-calls F` | GS time of every call of frame F |

A share in the profile is not a gain: check by measuring. Estimates from shares were wrong by 2.4–10 times, because most of the time is cache misses.

## 3. Layout of code and data

The EE's instruction cache is 16 KB, the data cache 8 KB, both 2-way. Moving hot code or constants costs 0.1–0.7 ms, often more than the optimisation itself. So the layout is pinned (`tools/ps2_linkfile.py`):

| File | What it pins |
|---|---|
| `src/platform/ps2/hot_funcs.txt` | the order of hot functions, reserves (`name 0xDEBUG/0xRELEASE`), offsets by I-cache sets (`@0x…`) |
| `src/platform/ps2/cold_runtime.txt` | the order of the other functions of `runtime.o` (generated by `tools/ps2_coldlist.py`) |
| `src/platform/ps2/layout_pins.txt` | the phases of libraries, `.rodata`, `.bss`; the game's sprite and object tables (`HM_TAB`, `gm_data.h`) |
| `src/gm/hm_tail.h` | `HM_TAIL` puts a new function at the end of `.text`; `HM_BSS_TAIL` puts a new variable outside the hot data |
| `Makefile.ps2`: `COLD_TAIL`, `LIB_TAIL`, `RO_TAIL` | new objects of the engine, of libraries and their constants go to the end, so that the rest does not move |

**Before measuring any edit of `runtime.c`, `draw.c`, `plat_gs.c`:**

1. `tools/perf/nmcmp.py old.elf new.elf`: 0 hot symbols moved, for DEBUG **and** release.
2. `tools/perf/rtasm.sh` + `asmcmp.py`: which functions have changed. Changed `lwc1` offsets mean that the `.rodata` constants have moved (a single `printf` string cost +123 µs in a fight).
3. Inlining in `runtime.c` is pinned (`--param inline-unit-growth=1000` + attributes, `GM_PIN`), because otherwise any edit changed GCC's decisions in other hot functions (≈ 0.1 ms).

* **A chain of functions** called one after another for every object must be checked for overlapping I-cache sets (address mod 0x2000): three functions on the same sets of a two-way cache evict each other every time. On the dance floor this cost 2.4 ms per frame. Clones (`name.constprop.0`) need their own lines, otherwise any edit of the file changes their order.
* **In `plat_gs.c`** do not call `gsKit_heap_alloc` directly and do not add an `ad_begin` with a new number of registers (or one more call of `set_test`): GCC then inlines `ad_begin`, and 74 hot functions move. Such code goes into a separate file (`screen_mode.c`).
* **Game data move hot tables too.** After adding languages the same game took 0.07–0.35 ms longer, although 0 hot functions had moved: the fonts in `gm_data.o` stand before `gm_sprites` and `gm_objects`, and those moved to other D-cache sets. Now the tables are separate sections with a pinned phase. After every change of the game data, not only of the code, run `fights.sh` against the previous build.
* **Techniques:** new code is `noinline, noclone` outside the hot list; temporary data go on the stack, not into `.bss`; move calls out of a hot loop; large vertex arrays go into the scratchpad.

**Starting from a USB stick.** Reading a whole ELF of 11.8 MB would take 12.48 s (945 KB/s, `SifLoadElf`, as in uLaunchELF). So the ELF is compressed to 3.0 MB (`tools/pack_elf.py`, unpacking takes 0.65 s), and the textures needed after the logos are in `art.bin` and are read in the background (`res_load.c`). lzma would take 4.5 s to unpack, so it is not worth it. After `ExecPS2` the game is not slower: both caches and branch prediction are on.

## 4. The `--opt-off` bits

A bit switches off an accepted optimisation (returns the old path). **There are no free bits**: measure new things with two ELFs.

| Bit | What it switches off |
|---|---|
| 1 | skipping invisible surface tiles |
| 2 | remembering the sin of the last two angles and the cos table |
| 4 | a circle as one fan |
| 8 | early culling of the invisible |
| 16 | waiting for DMA instead of copying a tile |
| 32 | GIF REGLIST |
| 64, 2048 | copies of the bbox of solids; a 64×64 grid of solids |
| 128 | integer precise masks |
| 256, 4096 | the cached `with` list; fast `with … solid =` |
| 512, 1024 | copies of the bbox for `place_meeting`; remembering the last bbox |
| 8192, 8388608 | the first line of a text without parsing again; sin / cos once per line of text |
| 16384, 1048576 | a quad straight into the packet; merging a quad into one polygon |
| 32768, 536870912 | sticky pieces of an oversized texture; CT24 |
| 65536, 131072, 4194304 | `ss_draw_rect`: direct sampling, segments, a merged pass |
| 262144, 524288, 2097152 | a surface snapshot: a key without a copy, long `pxlz` matches, `pref` |
| 16777216, 33554432, 67108864 | the cached Draw event; collisions only with non-empty targets; skipping `cleanup_deleted` |
| 134217728, 268435456 | writing a quad from registers; the vertex packet in the scratchpad |
| 1073741824, 2147483648 | cached culling columns; skipping hidden tiles |

## 5. Measured and rejected

Do not repeat without a new idea.

| Attempt | Result on the console |
|---|---|
| Collisions in a separate `collision.c` | +0.28…+0.65 ms |
| Quads as a fan (`TRIANGLE_FAN`) | gain < 1 %, more spread from placement |
| `GS_PRIM_SPRITE` | +20…+160 µs |
| Dropping tiles by UV before clipping | +35 µs |
| `pref` of the gsKit queue | −2 µs, noise |
| Indices of solids in the `with` cache | −57…+24 µs, the misses only moved |
| Vertex words prepared in an array | +82 µs |
| A packet of `draw_sprite_tiled` tiles | noise |
| Timing only behind a flag (a doubled body) | +85 µs |
| New hot functions simply at the end of the list | +0.16 ms in windows with text |
| Rare paths as separate functions | +0.10…+0.15 ms |
| A fast `fmod(a, 360)` | −1 µs, noise |
| Only `inline-unit-growth=1000` | +0.36…+0.66 ms |
| Runs of rows in `ss_draw_rect` | +10 ms on a restart |
| `write_room` in one pass | −4 ms on entry, +0.1–0.2 ms in play |
| Inline reading of a game variable in `GM_IGET` | not measured: `.text` +401 KB for a gain of ≤ 0.1 ms |
| Fast paths of `gm_add` / `gm_mul` / `gm_eq` | **the game state differs** from frame 600: GCC swapped the operands of `mul.s` ([PITFALLS.md](PITFALLS.md), section 3); replaced by typed code with a fixed order of operands |
| Pinning `.sdata` as well | four positions 0x400 apart, 10.30 ms each |
| The game's code with `-Os` instead of `-O3` | not measured: event code −12 %, but `gm_iget_inl` is no longer inlined |
