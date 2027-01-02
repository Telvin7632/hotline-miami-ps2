# Pitfalls

Mistakes that have already cost time. One item is one lesson: what happened and what to do. A new lesson goes into its section.

## 1. Method

* Take the engine's semantics from the runner (`HotlineMiami_Original.exe`) or from the code of OpenGMK, not from memory. OpenGMK emulates GM8, and GM7 differs in details ([GM7_RUNNER.md](GM7_RUNNER.md)).
* Call something "a fault of the game itself" only with proof that the original really does not fail there. `objTitle.color` turned out to be our mistake: "frame 0" after loading a room was missing.
* A tool can create a "fault" by itself: `--goto` lacks the state of the previous rooms, `--autoA` presses × in a fight too. First find out who changes the state (`--obj-log`, temporary printing in a separate `OUT=`).
* Numbers in the documents come only from the output of tools. Not found does not mean "not there": the first conclusion about the analogue stick of Updated was wrong.
* Switch a change of the engine's semantics by the version of the recording (`GM_RUN7`, `gm_rec_ver`) and prove it with two runs: old recordings give the old hashes, and the same scenarios with the header of an old version give the old reference.
* Update the reference `tools/scenarios/state_hashes.txt` in the same commit that legitimately changed the hashes, otherwise someone will look for a fault that does not exist.
* Do not hide the output of `git add`, tests and builds in `&&` chains: one commit was already incomplete because of that.

## 2. GML and the GM runtime

**Execution**

* **The code of an event goes on after `instance_destroy()`**, but the destroyed instance no longer touches anyone (`place_meeting` = 0).
* **The order of iteration is not the order of creation.** After the first destroyed instance `with` and the search by parent go by depth, collisions go in pairs "owner of the event → target" ([GM7_RUNNER.md](GM7_RUNNER.md), section 13). OpenGMK does it differently.
* `a` ≡ `a[0,0]`; `argument` without an index is `argument0`; `=` in a condition is a comparison (searching for assignments with a regular expression gives false proof).
* `globalvar` works from the moment it is executed, not from the start of the program ([GM7_RUNNER.md](GM7_RUNNER.md), section 5).
* The game has objects, sprites and rooms with the same names, and instance ids repeat between rooms: work with indices. The data of rooms with the same name are in `room0__161.json` (the field `file` in `rooms.json`).
* A condition "the frame has just passed N" (`image_index>12 and image_index-0.2<12`) may **never** be true in float: in double 61 steps of 0.2 give 11.99999999999999 < 12, while in float the difference is below the comparison tolerance (D-45). That is how the last boss died without a shot and a sound. The cure is `<=`.
* String buffers of built-in functions are exactly `strlen` of the result + 1: the string collector steps by length.

**Drawing**

* Draw events run without a window too: the game changes its state in them (reloading, `dir` in the menu). Step, on the other hand, sometimes draws (`objTutorialLight`).
* `screen_redraw` draws into the current target and does not depend on `set_automatic_draw`; baking the floor relies on this.
* A room is loaded between frames: Create draws outside an open frame. GM does not show the frame with a room change (D-74).
* `screen_refresh` shows a copy of the buffer (`D3DSWAPEFFECT_COPY`). A loop "draw, show" draws over itself: the letters of the exe have no half-tones, so it is not visible, but the letters of the port (`*_INT`) become bold. A shot from inside the loop is `--shot-refresh N:file`, because `--shot` takes the next frame.
* The corners of GM8 sprites are shifted by −0.5 and rasterized by the D3D rule. `draw.c` and `plat_gl.c` account for it, do not remove this.
* `draw_sprite_tiled` fills the whole room, not the screen.
* The camera sways all the time (`view_angle ≠ 0`): culling must support a rotated view. `d3d_set_projection_ortho` resets the cached culling bounds.
* The dream room `rmDream1` is dark before the conversation by design.

**Overlays and the transpiler**

* A GML overlay may call only those built-in functions that the game already uses. For the others `pack_data.py` makes empty stubs that return 0: that is how `min` in the mask menu gave 0 masks. Check that `BI(name)` exists in `src/gm`.
* Overlays must not add a new `global.x`: global variables are numbered by their first appearance, and all state hashes would move. Use the built-in `hm_*`. For the same reason a new overlay script is emitted **last** (`codegen_c.py: late`).
* Do not make the sprite table longer (`overlay_assets.SPRITES`): sprites created during the game are numbered after it, and the numbers are part of the game state. New sprites take the empty places of the exe's table (`HOLES`).
* The transpiler adds new instance variables only at the end of the numbering, and only assigned ones enter the state hash: the hashes of old recordings do not change.
* Type analysis (`tools/gmlc/typeinfer.py`): a new built-in function that can return a string or its own argument must be in `STRING_BUILTINS` or `JOIN_BUILTINS`, otherwise the string silently becomes zero. `test_typeinfer.py` guards this, and on a PC the runtime error "typeinfer: string in a numeric expression".
* The state hash must not contain service counters that legitimately change after a restore. A room snapshot writes the whole instance structure, so clear service fields in `write_instance`.
* **Translate the game's text only when showing it** (`lang.c`): the logic compares strings, for example the maximum score by the level's name and the player type by the words in the list of bonuses. A new function that draws or measures text must be in `src/gm/lang_fns.h`, otherwise the text stays English; engine text that breaks lines by itself calls `gm_tr` first.
* `fonts.json`: a glyph is `glyphs[character code]` (not `code − 32`), the advance is the fourth element.

**Checking**

* `LY = +32767` in `--press` is up. Without × in the menu the global variables are not set, which gives thousands of runtime errors.
* In the PS layout × is both A and the triggers of the exe. If A starts an action and a trigger continues it (or the other way round), the same held × works twice: the latches are in `padmap.c`.
* Finishing an enemy in the metro is the right trigger, not A; a player who stands still dies first, so check fights with recordings of real play.
* A test that moves an instance directly from C must call `gm_bbox_dirty`: otherwise `place_meeting` sees the old rectangle.
* Test an animation from its first frame, not from a point one step before the event: the boss scene started at 11.95 and hid the fault.
* An event of the port that consists of a single call looks in the comparison as if "everything is gone": look inside the call.

## 3. The EE and the compiler

**Numbers**

* The FPU rounds towards zero and has no denormals: accumulated values drift away from x86. Only the console repeats a recording exactly; on a PC `hm_gssim --rtz` comes close.
* Multiplication on the EE's FPU is inexact even for integers (`257*1->256.999969` in every log, `fpu_selftest`) and depends on the order of the operands of `mul.s`. An edit of `value.c` after which GCC changed `b·a` to `a·b` altered the game on the console from frame 600, although a PC showed no difference. So the game's arithmetic goes only through `gmn_*` (inline assembly with a fixed order, `gm_typed.h`) or `gm_*`: GCC may reorder or regroup an ordinary C expression (`-ffast-math`). Check edits of code with game arithmetic by state hashes on the console (`shash_diff.py`), not only on a PC or in PCSX2.
* The state hash on the EE tells +0 from −0, and `-ffast-math` lets GCC change the sign of zero in a recompiled function. If hashes on the console differ for a while and are equal on a PC, look at the sign of zero first.
* `c/255.0f` for 255 gives 0.99999994. Check "white" with the threshold 254.5/255 and alpha with `a_gs() == 128`.
* `float` ↔ 64-bit integer goes through `double` in libgcc: use only `gm_u64_to_real` / `gm_real_to_i64`. `long` is 32 bits on the EE and on Windows.
* `nmcheck` looks at objects, not at the ELF: the final file has `__adddf3` from libc, but we do not call it.

**Memory**

* The stack is 128 KB, the largest measured peak is 102,192 B (`rmSequence1`, conversations). GCC keeps every temporary `GMValue` in its own slot.
* `memalign(64, 65536)` in newlib fragments the heap. Surface tiles live outside the heap (`ram_split.c`); check the RAM reserve with long play, not with a short run.
* A large block that is freed and requested again and again also makes the heap grow: while it is gone, small blocks take its place. Light packets of 300–480 KB brought it from 8.4 to 18.6 MB with 7.5 in use in 1 h 41 min. Watch `arena_kb` in the `stat` line, not only `heap_kb`: `arena_kb` never goes down.
* `game_restart` erases variables, but not resources created during the game (sprites, surfaces, `mp_grid` grids): whatever only a variable referred to stays forever. `restart_reset` frees them (`runtime.c`). The check is equal rounds "menu → level → pause → exit" in PCSX2 with `--turbo 4`: `heap_kb` at the same point of a round must stand still.
* **`malloc` can move the tiles of software surfaces** (`_sbrk` → `ra_brk_hook` → `brk_reclaim`), but to GCC `malloc`, `calloc` and `realloc` do not change other memory: a `t->px` read before the call stays in a register, and writing a flag "for the hook" vanishes completely. Do not allocate between reading `t->px` and using it, or else put the barrier `__asm__ volatile("" ::: "memory")` and read again. A flag for the hook must be `volatile`. A PC does not show this, because there `malloc` does not call `_sbrk`; `test_heap_tiles_do_not_grow_the_heap` guards it.
* Frame code must not allocate through `gm_xrealloc` (a failure stops the game): in the largest rooms the floor tiles take all RAM and ≈ 2 KB is free. After changes in the instance lists run `--goto 340:rmEurogamer` and `rmHighballer` in PCSX2 (≥ 45 s).
* GCC also removes `malloc` itself if the result is not used: to occupy RAM artificially (`--ram-hold`) the pointer must be `volatile`.
* `p[k - d]` with `unsigned` and `d > k` "works" on the EE, but on a 64-bit PC it reads out of bounds. Check codecs under ASan.
* Game arguments: more than 256 bytes overwrite `.bss`.

**System and build**

* The EE kernel meets an INTC interrupt that is enabled without any handler with the message `# INTC(2) Handler does not exist.` and stops forever. On the console this is just a freeze, the message is visible only in the PCSX2 log. So call `DisableIntc` first, then `RemoveIntcHandler`.
* The game's main thread has priority 1, the highest. It waits for vsync by polling and does not give up the processor, so for a background thread `res_load.c` lowers the main one to 64.
* New code that draws text does not belong in `draw.c`: a call of `gmb_draw_text_transformed` or `hud_width` from inside the file makes GCC split `draw_text_ext` (`.constprop`), and 70–80 hot functions move. The check is `tools/perf/nmcmp.py`.
* Weak stubs in mingw (PE/COFF) do not work as in ELF; `tools/win_stubs.py` is for them.
* `libpatches` and gsKit are built with LTO: linked together they merge into one object, and the code of gsKit moves. So `libpatches` and `libmc` are separate ordinary objects (`Makefile.ps2`, `sbv_patches.o`, `mc_lib.o`).

## 4. GS, gsKit, DMA

* GS coordinates have a step of 1/16 pixel and the fraction is dropped: the runner's `+0.01` at the edge of `draw_rectangle` is lost, and the last row stays uncovered. So `gm_rect_fill_eps` = 1/16 (`draw.c`, `plat_gs.c`).
* `gsKit_texture_send_inline` queues a reference to EE memory, and `gsKit_queue_exec` does not wait for DMA: do not free or change buffers before it ends (pinning in `texstore`, copying a tile on write).
* gsKit without `GSKIT_DEBUG` does not check the limits of the queue; `plat_gs.c: queue_room` does.
* `CSR.FINISH` is managed by gsKit itself. Writing `CSR = 2` hangs the next queue; the end of drawing is found only by polling (`plat_gs_wait_finish`).
* Do not execute an empty queue: with `FirstFrame = 0` gsKit waits forever.
* Changing the video mode during the game is another `gsKit_init_screen`: the GS has to finish drawing, the queue has to be empty, `CurrentPointer = 0`, `ActiveBuffer = 1`. All GS registers are reset, including those set once per frame, and the size of the frame buffers changes the whole VRAM layout (`plat_gs.c: plat_gs_screen_sync`).
* GIF `PRE` works only in PACKED. In REGLIST the PRIM field is ignored; set it with a separate A+D. Compare new GIF semantics with the behaviour of the hardware, not only with `hm_gssim`.
* Read from VRAM (VIF1) in pieces that are multiples of 8 qwords.
* Pin the resources of one primitive in the VRAM ring, otherwise the next allocation evicts the previous one. A texture larger than the ring evicts itself on every frame (the Devolver logo).
* Render targets fragment VRAM: place a new target again after losing an old one (`plat_surface_create`).
* The game still holds the number of a lost (D-72) surface in `global.surf*`. If a new surface gets it, foreign code will draw into it: the pause in `rmHotelSuite` erased the blood on the level's floor. `plat_gs.c: surf_slot` gives out the numbers.
* `bm_max = 2`, `bm_subtract = 3`; the comments of OpenGMK have them swapped.
* Buffers for `write` over PS2Link must be aligned to 16, otherwise only the beginning arrives.
* A waiting loop in debug code needs `DelayThread`, otherwise `ps2client reset` does not work.
* A 2× sprite exactly on the pixel grid puts the edge of a texel exactly on a pixel: rounding in the interpolation sometimes takes the neighbouring row, and a still picture gets jagged. Shifting it by 0.02 of a world pixel removes this (`card.c`). It is not visible in levels: the view turns slightly.

## 5. Sound (SPU2, IOP)

* The SPU2's interpolator dampens the highs: −3.3 dB at a quarter of the source rate, −6.5 at 0.35. The converter compensates for it (`hm_audio.c: fir_init`), nothing else needs a boost.
* SPU2 ADPCM at 44.1 kHz crackles on loud bright songs: 4 bits of difference cannot follow the highs. The average signal / noise (25–35 dB) does not show this; look at the worst milliseconds. So the music is PCM; the SPU2's voices can only play ADPCM, PCM goes through the block input of the core (AutoDMA), always at 48 kHz.
* The block input holds two more blocks (11 ms): after stopping, mute it with the volume (`BVOL` 0) instead of only clearing the buffer. `SD_TRANS_WRITE_FROM` in PS2SDK's libsd does not reduce the length by the offset and reads past the end of the buffer.
* An ADPCM block is 28 samples. Bring a loop of any length to a whole number of blocks by stretching its end, not with silence: otherwise the joint is heard.
* The last block of a one-shot sound is silence with the end flag: the voice stops as soon as it has read the block, and the last ≈ 12 samples do not come out.
* The `bgm` commands refer to a song's number: `sxeasy_play` unloads the old one only **after** starting the new one.
* `host:` in PS2Link is protected by a semaphore: the IOP (music, 192 KB/s) and the EE (log, input recording) can read at the same time.
* Capturing the PCSX2 output through Windows includes the system's compressor and processing: music cannot be compared with the model sample by sample. For clicks and channels use an even quiet tone instead of a song. Compare levels without TimeStretch: on noise it takes away ≈ 3 dB. The 60 Hz bass is 1.4 dB quieter there because of the emulator's output filter.

## 6. Memory Card (libmc)

* `mcOpen` passes the flags to the module untranslated: 1 is read, 2 is write, 0x200 is create. `O_RDONLY` / `O_WRONLY` of newlib are 0 and 1, that is "nothing" and "read".
* `mcInit` waits forever without the `mcserv` module: first bind the RPC `0x80000400` yourself, with a timeout (`mc_ps2.c`). While the IOP reads the disc in the background, binding does not make it in 0.5 s: first the card, then background reading.
* `mcGetInfo`: −1 is **success** (the card is new since the last call), −2 is not formatted, less means no card. Send commands one at a time, the next one only after `mcSync`.
* `mcOpen` for reading: −4 (`sceMcResNoEntry`) means no file or folder; **any other negative value is a failure of the card, not "no file"**. `mcRead` on a page with an uncorrectable ECC (an interrupted write) returns all bytes with garbage and no error; only a CRC shows it. Checked in PCSX2 with BIOS 2.00.
* PCSX2's folder cards are filtered by the ELF's name: the game writes files and does not see them after a restart. For checks use a `.ps2` image (`tools/pcsx2_card.py`).
* **The icon in the console's browser.** The browser does not show a model with more than ≈ 1800 vertices (1776 is still fine, 1830 is not; BIOS 2.00) but says "Corrupted Data", although the file is intact. A triangle is visible from one side only, and the normal does not affect this. Equal bytes on the card do not prove anything here; look with the browser itself: PCSX2 with the key `-bios` and a test card (on a copy of the BIOS folder, because the first setup writes to `.nvm`). `tools/tests/test_mc_icon.py` keeps the limits.

## 7. USB stick, disc, starting

* **`ExecPS2` destroys a part of PS2Link on the EE:** the game works, the log arrives, ping answers, but `reset` and `execee` do not get through until PS2Link is restarted by hand. `ps2-packer` starts a game this way; our own unpacker (`tools/ps2pack`) simply jumps to the entry point.
* `ps2client reset` is carried out by PS2Link's thread on the EE, which gets the processor only when the game blocks: for `host:` the release build keeps a `DelayThread(200)`.
* After uLaunchELF foreign modules (pad, card, USB) stay on the IOP, so the game resets the IOP itself (`boot_dev.c`). Over PS2Link it must not: the connection lives on the IOP.
* `usbhdfsd` reads only FAT; FAT32 and exFAT need `bdm` + `bdmfs_fatfs` + `usbmass_bd`. A stick does not appear at once (PCSX2: 0.6 s), before that `open` returns −12.
* Disc image: the type is decided by the size field of the root folder (exactly 2048 means CD), and the DVD driver in ROM finds no files if the path tables are in sectors 18–20; they must start at 257, as on game discs. Opening a file then fails silently and the game does not start.
* The font set of the chosen language is read by the same thread as `art.bin`, out of turn. Afterwards the position in the file is different, so every sequential read first returns to its place (`res_load.c: art_read`; `test_art.py: test_loader`).
* `ln` into a build folder is the same file: a generator that rewrites it in place also changes the copies next to old ELFs. `art.bin` is deleted first.
* `loadelf` and `cdvdman` print a path without `\`; it is only the printing.

## 8. What each tool sees

| Tool | Does not show |
|---|---|
| `hm_headless` | drawing (the platform is empty) |
| `hm_sdl` | culling, software surfaces and PS2 memory |
| `hm_gssim` | time, EE and GS caches, DMA timing relative to the display (flicker) |
| PCSX2 | the EE cache, GS time; the hardware renderer tints the Devolver logo orange (`--sw` does not); it does not repeat a console recording for long: its FPU is different |
| the console | equal hashes with a PC for longer than ≈ 130 frames (FPU rounding) |

**State hashes**

* **The changes from Updated work only with `--layout ps`.** The default layout of `hm_headless` and `hm_gssim` is `exe`, which does not have them, and `refcmp.py` also plays by the rules of the exe. That is why no lift moved in version 1.0 while all checks passed. A change from the port needs a check with `--layout ps`; exits and ends of levels are in `test_exits.py`, the whole game is in `test_story.py`. What a new version of the rules `hm_upd(N)` changed is shown by `python3 -I tools/ver_diff.py OLD NEW`: every difference must be explained by an intended change.
* When comparing runs, set the same `--seed` (or any keys on the PS2, then the seed is 0) and `--layout ps` for console recordings: without it a recording silently does nothing and the hashes "match".
* `--hash` takes only one range, the last one.
* The hash in `hm_gssim` and on the console contains surface numbers, and those depend on video memory. `hm_headless` decides whether the game itself has changed.
* The hash in another language is different, and this is not an error: chapter cards take a random number per letter. Compare variables. To replay a recording in another language, change the `U` line of the recording and the last line of `*.vol`.

**Shots**

* A frame for comparison must have content: frame 330 of the menu is almost black, take 600.
* `cmp_shots.py` shows a difference of ≈ 21 % for frames that are equal byte for byte: it is for a PC ↔ PS2 pair.
* `hm_gssim` draws ≈ 12 frames/s. If only surfaces are needed (`--dump-surf`, `--surf-hash`), use `--no-raster`: the same bytes, but a hundred times faster. If one frame at the end is needed, use `--raster-from F`, with F earlier than START: otherwise the background of the pause and the puzzle is black.
* `hm_gssim` reads an unknown key as the number of frames: an empty run without an error.
* An input recording restores the screen mode in which it was made (the `C` line, D-90), and it wins over `--mode`. Check it by the line `[gs] screen mode=`.

**Log and measurements**

* The PS2 log is ASCII only: the IOP console drops Cyrillic.
* A counter by which the engine makes decisions (for example how heavy a frame is, D-92) must not include printing the log and the state hash: otherwise the game behaves differently while being measured.
* The WSL clock jumps back (`dmesg`: "Time jumped backwards"). Measure time with `time.monotonic()`, and repeat a strange number before explaining it.

## 9. Working environment

* WSL has ≈ 16 GB of RAM, and without memory all of it goes down together with VS Code. One compiler of the game takes ≈ 300 MB, and many tests call `make` themselves: with an outdated build several such `make -j16` at once brought the system down twice. So `run_tests.py` builds the game once before the tests. Run heavy things one at a time and under a limit: `systemd-run --user --scope -p MemoryMax=8G -p MemorySwapMax=0 …`, then only that process is closed.
* Windows does not open WSL's symbolic links through `\\wsl.localhost` (PCSX2 `host:`); make hard links.
* **Windows does not distinguish case in file names:** `bgm_Close` and `bgm_close` are two scripts of the game but one file, and seven scripts were silently lost. Make file names from game data unique regardless of case (`export.py: _unique_filenames`). Write the text files of generators with `newline="\n"`.
* Python 3.14 for Windows compresses with zlib-ng: the unpacked data are the same, the packed ones are not. Compare builds from different systems by unpacked contents.
* `pkill -f` and `pgrep -f` also find your own shell. Stop a recording on the console with `kill $(pgrep -x ps2client)`.
* Bash reads a script while running it: do not edit a `.sh` that is running now.
* After working with `git worktree` use `git worktree remove`.
