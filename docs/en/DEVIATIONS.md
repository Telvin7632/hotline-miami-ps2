# Deviations from the original

The original is the GML from `HotlineMiami_Original.exe` plus the changes of the Updated version ([UPDATED_PORT.md](UPDATED_PORT.md)). Every deliberate deviation is marked in the code as `// DEVIATION(D-xx): reason` and described here. Differences between Updated itself and the 2012 exe are listed only when this port does them in another way or can switch them.

The next free number is **D-107**. The numbers of removed entries (D-79, D-81) are not reused.

"Up to `HMREC N`" elsewhere in the code means that old input recordings are replayed with the behaviour of their time. The old exe controls are available in the tools with `--layout exe`.

## 1. Numbers, pace and memory

| ID | In this port | Why | Where |
|---|---|---|---|
| D-45 | Real numbers are `float`, in GM they are `double`. The GM 7.0 runner compares numbers exactly; here the comparison has a tolerance of `1e-13 · 2^29 ≈ 5.4e-5`, so that accumulated values take the same number of steps | the EE has only a 32-bit FPU | `gm.h`, `value.c`, `runtime.c`; the PC build with `DOUBLE=1` is for finding differences. The tolerance swallowed a shot of the last boss, so that condition is changed in `updated_rest.py` (`objBoss4`) |
| D-70 | The last bits of accumulated fractions differ from a PC | the console's FPU rounds towards zero and has no denormals | covered by the tolerance of D-45; `hm_gssim --rtz` shows it on a PC |
| D-76 | The pace is NTSC vsync (≈ 59.94 Hz), not a timer at 60: ≈ 0.1 % slower | hardware | `main_ps2.c` |
| D-77 | `sleep(t)` before a `screen_refresh()` outside the frame waits for `t` minus one vsync period | showing a picture on the PS2 waits for vsync by itself, the runner shows it at once | `main_ps2.c: ps2_sleep` |
| D-92 | In heavy scenes a frame appears one vsync (16.7 ms) later after the input: the EE does not wait for the previous frame to be shown but builds the next one. This starts when the EE has worked for more than 14 ms or a vsync was missed, and lasts 2 s more | otherwise a frame longer than 16.7 ms loses a whole vsync although its neighbours have time to spare. The logic, contents and order of frames are the same | `plat_gs.c: pace_next`, `test_gssim_ahead.py`; `--kick-kb 1128` switches it off |

## 2. Picture

| ID | In this port | Why | Where |
|---|---|---|---|
| D-60 | The level surfaces `room×3` are stored at 2/3 scale (2× world) as 128×128 tiles in RAM | 4 MB of VRAM, 32 MB of RAM | `soft_surf.c`, `plat_gs.c` |
| D-66 | The 1200×768 view port is shown on a 640×448 screen; there are four ways to fit it, D-80 is the default | another resolution | `plat_gs.c`, the `--mode` key |
| D-67 | `bm_subtract` and `bm_max` into a render target are done by moving a channel into alpha; surfaces above 512 pixels and `bm_max` are approximate | the GS has no factors with the source colour | `plat_gs.c: rt_shuffle` |
| D-69 | The alpha of a render target is exact for T8 sources and without a texture; for CT32, surfaces and lines it is approximate | the GS writes the source alpha, D3D8 blends it | `plat_gs.c` |
| D-72 | The game may lose a surface that the current room does not use when VRAM, RAM or places in the table (64) run short | the game creates surfaces and does not free old ones; to the game this is the same as a lost D3D device | `plat_gs.c: lose_idle_rt, lose_idle_soft, lose_idle_slot, surf_slot` |
| D-78 | 240p: 640×240 without interlacing, a world pixel is 2×1 frame pixels, 320×240 of 399×255 is visible | a menu choice for tube TVs (D-90); VRAM: framebuffers 2 × 640 KB, 15 tile cache slots | `plat_gs.c`, `draw.c: tv_safe` |
| D-80 | The default mode is "whole 2×": 448i, a world pixel is 2×2 frame pixels, 320×224 of 399×255 is visible (40 and 39 cropped at the sides, 16 and 15 at the top and bottom). The interface is moved to the visible edge. Lines wider than 320 are wrapped by words. The fight labels are scaled to 0.8, the same share of the screen as in the original. The menu title (0.795), chapter names (0.78…0.87) and a few long texts are smaller; the puzzle cells stand in two rows of 8; the phone in a conversation is 24 pixels higher | sharp pixels instead of stretched ones | `plat_gs.c: screen_map`, `hud_anchor.py`, `draw.c: hm_*`, `test_hud_anchor.py`, `test_puzzle.py` |
| D-82 | The frame under the pause menu is a copy of the last frame in VRAM (320×448), not the file `pause.bmp`; the menu text has its own 400×256 surface. If there is no room, the background is black | VRAM: 560 KB during the pause; text on the level's surface cost 22 ms per frame | `plat_gs.c: plat_dyn_from_screen, shot_draw`, `draw.c: hm_pause_surf` |
| D-93 | The credits and the film with the date: the 1200×768 surfaces that the game redraws every frame are stored smaller (smoke 200×128 with bilinear sampling, film 400×256), blending has 128 alpha levels. Invisible lines of the credits are not drawn | otherwise a frame of the credits took 2 s and one of the film 0.53 s; now it is ≈ 60 frames per second | `soft_fx.c`, `plat_gs.c: fx_create`, `draw.c: hm_text_lines`, `test_soft_fx.py` |
| D-104 | The room tilts in the direction of Updated, mirrored from the 2012 exe. In the hospital it tilts as in the exe: the movement there is made for it | the port puts the angle into the camera matrix (`0x424490`, `0x8bb8f0`), the runner into the "up" vector (`0x4a066c`) | `draw.c: s_tilt`, display only; `test_picture_tilts_as_in_the_port` |

## 3. Sound and vibration

| ID | In this port | Why | Where |
|---|---|---|---|
| D-68 | The small motor of the pad only switches on and off | hardware | `pad_ps2.c` |
| D-83 | The overall level is half of the SPU2 scale (−6 dB), the same for music and effects | headroom so that the sum is not clipped; the balance is unchanged | `snd_format.h: SND_HEADROOM` |
| D-84 | The chorus and flanger of two sounds are applied in advance, with the same phase every time | the SPU2 has no such effects; only used with the exe's sound model (D-88) | `hm_audio.c: effect` |
| D-85 | Sounds are heard without the ≈ 110 ms delay of DirectMusic; `sound_isplaying` still counts it (7 frames) | the delay belongs to the PC, but the game's random numbers depend on the answer | `sound.c` |
| D-86 | There is a SOUND STEREO / MONO choice; mono is (L + R) / 2 in both outputs | convenience; the original has none | `updated_menu.py`, `sound.c`, `snd_core.c` |
| D-88 | Effects sound as in Updated: the volume is linear (0.87 → −1.2 dB, not −12.5), mono is −3.0 dB instead of −7.1, a repeated start cuts the previous one. The sample rate is 22,050 Hz, as in the exe, not 44,100 | in the exe the effects are much quieter than the music; the rate is because of SPU2 memory | `pack_audio.py` (`--sound exe` is the exe's model), `hm_audio.c`, `snd_core.c: SND_F_ONE` |

## 4. Controls, menus and mechanics

| ID | In this port | Why | Where |
|---|---|---|---|
| D-46 | The game sees the marker files `steamoff` and `xbox` | the PS2 has no Steam and no keyboard | `main_*.c` |
| D-47 | The libraries Steam, AlienFX, vcapture, cleanmem and Oddio are calls that do nothing | there is no counterpart | `external.c` |
| D-48 | `display_get_width` and `display_get_height` return 1200×768 | there is no PC monitor | `draw.c` |
| D-49 | PC only: the keyboard works as a pad | debugging | `main_sdl.c` |
| D-71 | The PlayStation controls of Updated. A conversation opened with × moves on only with a new press, and holding it for 30 frames skips it; the finishing blow is a separate press too. SELECT does not pause the game, in menus it means "back". The window in `rmHotelSuite` also opens with × | in the exe these actions have different buttons (A and RT), here they share one | `padmap*.c`, `updated.py`, `test_padmap.py`, `test_x_rules.py` |
| D-73 | The mechanics of Updated that the exe lacks are always on: ○ puts the weapon down, the × sign above the arrow, the red lock-on cursor, movement that follows the stick's tilt, the mask choice after Restart, skipping dreams and the tutorial by holding ×, and the other changes. "STAGE CLEAR" does not wait for a crawling enemy | there is one game, Updated | `updated*.py`, `updrest.c`, `draw.c`, `runtime.c` |
| D-87 | Looking and locking on work as in Updated. When the screen crops the edge, the camera moves less (165 × 115.1 instead of 196.6 × 131.1, in 240p 165 × 123.4). With L2 held the right stick only looks and does not switch the target. The arrow to the target is drawn over the labels | to keep the player in the visible part | `updated.py: apply_aim`, `draw.c: hm_lock_arrow, hm_look_x`, `test_aim.py` |
| D-89 | The menu is that of Updated, but without LEADERBOARDS and cloud saves | there are no Steam services | `updated_menu.py`, `test_menu.py` |
| D-90 | OPTIONS has RESOLUTION: 480I (D-80) or 240P (D-78), which switches at once. Holding SELECT at start returns to 480i | different TVs | `updated_menu.py`, `plat_gs.c: plat_gs_screen_sync`, `screen_mode.c` |
| D-94 | The Abstraction Games logo is a second phase of `objDevolver`, not a separate room as in the port | the room numbers stay the same; +10.6 KB in the ELF | `updated.py: apply_logo`, `draw.c: hm_logo_*`, `test_logo.py` |
| D-95 | The EXPOSED level is always in the level select | the original shows it if the file `exposed.lvl` lies next to the game; on the PS2 there is nowhere to put it | `vfs.c: gm_exposed`, `test_exposed.py` |
| D-98 | Twelve rooms come from the data of Updated, the others from the exe. Room 158 (`rmBikeEnding`) is not taken: it is wider in the port | the level changes of Updated | `updated_rooms.py`, `runtime.c: gm_room_def`, `test_updated_rooms.py` |
| D-99 | The 27th mask, Russell: a black and white level, blood and interface in colour, a red background. Grey for tinted sprites is slightly different from the port; Zoo Keeper needs 27 masks | the GS has no shaders: the curve is applied to the palette. In the port only PlayStation has this mask | `cowmask.c`, `cowmask.py`, `test_cowmask.py` |
| D-100 | The bars of a conversation disappear as soon as it is closed | a fault of the game itself: a conversation closed in its first 16 frames left them on screen | `updated_rest.py: _BARS_CLOSE`, `test_dialogue_bars_never_stick` |
| D-103 | The last conversation with the janitors: the answer to "Who are you working for?" is exactly 3 lines; a stick still tilted from walking does not move the choice | faults of the game itself: the typo `message=2` for `messages=2` added a line that belongs elsewhere | `updated_rest.py`, `test_final_dialogue_answers` |

## 5. Saves and achievements

| ID | In this port | Why | Where |
|---|---|---|---|
| D-91 | The game saves to a Memory Card: all files together, with a CRC-32, in two alternating copies (`HOTLINE_PS2/save.0`, `save.1`). The game does not format a card or overwrite someone else's data; a copy that cannot be read is tried three times and left alone. The icon in the console's browser is the Richard mask, built from a picture in the user's copy of the game | there is no disk; losing power while writing leaves a complete old or new save | `mc_save.c`, `mc_ps2.c`, `pack_mc_icon.py`, `test_mc_save.py` |
| D-96 | The card screen: OPTIONS → MEMORY CARD (slot 1, slot 2, don't save). It opens by itself if there is no save but two cards; if both have one; if there is nowhere to save; if the last write failed. While writing, the port's icon is shown in the corner | the game and the port have no card choice | `card.c`, `mc_save.c: co_scan, mc_save_pick`, `test_card_ui.py` |
| D-97 | The 35 achievements of Updated are inside the game: a small label for ≈ 2 s and an ACHIEVEMENTS item in place of LEADERBOARDS. The counters are on the Memory Card. On entering the menu the conditions are checked again from the save | there is no platform to show them; the look is our own | `achieve.c`, `achievements.py`, `test_achieve.py`; icons — `steam_icons.py` |

## 6. Languages

| ID | In this port | Why | Where |
|---|---|---|---|
| D-101 | Ukrainian. Only the display is translated: comparisons, saves and numbers stay English. Long names take two rows; the score screen omits the word "РІВЕНЬ" (level) | the game does not have it. The width of the letters on chapter cards affects the random numbers, so the language is recorded with the input | `lang.c`, `lang/uk.po`, `test_loc.py` |
| D-105 | The seven languages of Updated come from the user's copy of the game; the GOG edition has no Japanese, so neither has the game built from it. Ours are ≈ 40 texts that the port does not have and 19 replacements where a line does not fit on 4:3 or is wrong. Texts are placed for the visible 320 pixels of 399. The date before the apartment is drawn on a clean screen every time | otherwise the half-transparent letter edges of the port add up to solid ones | `lang/*.po`, `pack_lang.py`, `hud_anchor.py`, `test_loc.py` |

## 7. Fixed

Faults of this port that the code still refers to.

| ID | What was wrong | How it was fixed |
|---|---|---|
| D-65 | surfaces were not kept between rooms | a snapshot of `surf3` in tiles compressed with `pxlz`, drawn back tile by tile (`ss_snap_draw_same`) |
| D-74 | the frame with a room change was shown: the menu flashed | `gm_state.presented` |
| D-75 | the order of tiles of the same depth depended on `qsort` | the tile's number in the room is the second key |
| D-102 | the runtime followed OpenGMK (GM8) where GM 7.0 behaves differently: the order of `with` and collisions, masks of imprecise sprites, `lengthdir_*`, `make_color_hsv`, `ds_list_shuffle` | as in the runner: [GM7_RUNNER.md](GM7_RUNNER.md), section 13; `test_run7.py`, `test_hsv.py`, `test_refgm.py` |
| D-106 | `rmRewind`: 1.7 s of black screen while the date had to appear | `surface_reset_target` outside the frame sets the projection to the whole window, as the runner does (`0x4a2ba8`); `draw.c: window_view` |
