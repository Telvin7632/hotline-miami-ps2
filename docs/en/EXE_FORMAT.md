# The format of `HotlineMiami_Original.exe` (GameMaker 7.0)

Fully parsed by `tools/gm7dec` (2026-11-08) and covered by the tests in `tools/gm7dec/tests`. The semantics of the runner itself are in [GM7_RUNNER.md](GM7_RUNNER.md).

**The exe level** (`tools/gm7dec/exe.py`):
* Header `(1234321, 700)` at offset `0x1E3660` → `debug`, settings of version 702 (23 fields, an optional loading image as a zlib block, 8 more fields; among them `interpolate=0`, `treat_uninitialized_as_0=0`), the DLL name `D3DX8.dll` + the zlib DLL.
* Game data: `u32 length` + zlib (from `0x234E9F`, 18,354,296 B) → 21,263,138 B.

**Outer encryption** (`crypto.py`):
* Inside the unpacked block: `garbage1:u32, garbage2:u32`, `garbage1×4` B, **`seed:u32` (= 7907)**, `garbage2×4` B, then the ciphertext from `0x5028`.
* The permutation table is generated from the seed by the standard GM 6/7 algorithm: `a = 6 + seed%250`, `b = seed/250`, 10,000 swaps `j = (i·a+b)%254+1`.
* Decryption: `plain[k] = (rev[enc[k]] − k) & 0xFF`, where `k` is the absolute offset (SHA-256 `958d2ec2…a383a`).

**Scripts:** a zlib block whose body is substituted with the same kind of table and a **fixed seed 12345** (`enc = table[plain]`): 4 bytes of length + the code.

**Sections of the decrypted stream** (offsets in the stream):

| Section | Offset | Section / record version | Slots / used |
|---|---|---|---|
| Header (`unknown0`, `game_id`, GUID 16 B) | 0 | — | — |
| Extensions | 24 | 700 | 0 |
| Sounds | 32 | 400 / 600 (data — zlib) | 71 / 67 |
| Sprites | 10 484 074 | 400 / 542, frames 540 (BGRA, zlib) | 1475 / 1425 |
| Backgrounds | 15 433 031 | 400 / 543, images 540 | 5 / 4 |
| Paths | 15 509 420 | 420 | 1 / 0 |
| Scripts | 15 509 432 | 400 / 400 | 844 / 405 |
| Fonts | 15 657 192 | 540 / 540 | 32 / 24 |
| Timelines | 15 940 069 | 500 / 500 | 2 / 2 (empty) |
| Objects | 15 940 127 | 400 / 430, actions 440 | 869 / 848 |
| Rooms | 17 281 414 | 420 / 541 | 169 / 152 |
| Tail | 21 225 346 | `last_instance_id`, `last_tile_id`, included files (620), Game Information (600), library init (500), room order (700) | — |

The room order is followed by 11,728 B of random filler.

**Records:**
* Object: `ver=430, sprite, solid, visible, depth, persistent, parent, mask, max_event=10`, then for each of 11 event types a list of `(number, list_ver=400, count, actions…)` ending with `-1`.
* Action: `ver=440, lib, id, kind, may_be_relative, is_question, applies_to_something, exe_type, fn_name, fn_code, argc, n_types, types[], applies_to, relative, n_args, args[], not`. The code is in `args[0]` for `kind=7`, as plain text. The D&D actions in HM are `action_execute_script` (a script index) and `action_if_variable` (controls the next action).
* Sprite: `ver=542, w, h, bbox_left, bbox_right, bbox_bottom, bbox_top, transparent, smooth, preload, bbox_mode, precise, xorig, yorig, n_frames`; frame: `540, flag, w, h, zlib(BGRA, rows from top to bottom)`. Transparency is already applied (alpha is binary, 0/255). Mask: `precise=1` → pixels with `alpha>0`; `precise=0` → the bbox rectangle.
* Room: `ver=541, caption, w, h, speed, persistent, color, draw_color, creation_code`, 8 backgrounds × 10 fields, `views_enabled`, 8 views × 14 fields, instances `(x, y, object, id, creation_code)`, tiles `(x, y, bg, tile_x, tile_y, w, h, depth, id)`.

**Editions of the game** (`editions.py`, 2027-01-02). The SHA-256 above is for Steam. GOG has another exe and WAD, but the data are the same except for this:
* `objTitle` Create: the line `global.steamon=0` works in GOG and is a comment in Steam;
* the room order: `rmEnableSteam` is the first in Steam and the 144th in GOG;
* the WAD has no Japanese (neither lines nor the `*_JP` fonts) and no lines from 1892 on, and two achievement descriptions (1808, 1832) differ.

The extractor brings this to the Steam form: the generated game code of both copies is equal byte for byte. An unknown edition is an error.
