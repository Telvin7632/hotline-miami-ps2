# Tools and commands

All commands run from the repository root. How to measure speed: [PERFORMANCE.md](PERFORMANCE.md); known traps: [PITFALLS.md](PITFALLS.md). To only build the game, section 1 is enough.

## 1. Building

```bash
# PS2 environment (for make, nm, objdump, addr2line)
export PS2DEV=/usr/local/ps2dev PS2SDK=/usr/local/ps2dev/ps2sdk GSKIT=/usr/local/ps2dev/gsKit
export PATH=$PATH:$PS2DEV/bin:$PS2DEV/ee/bin

tools/build_all.sh [--clean] [--no-ps2] [--jobs N]     # everything from a clean copy of the game: data → code → tests → PC → PS2 → nmcheck

# the same step by step
python3 -I tools/gm7dec/extract_all.py raw_dump/HotlineMiami_Original.exe --wad raw_dump/wad_assets/GL   # → build/extracted/
python3 -I tools/gm7dec/steam_icons.py --steam "/mnt/c/Program Files (x86)/Steam"   # achievement icons from the Steam cache (open the game's achievement list in Steam once)
make -f Makefile.pc gen                                # GML → C, runtime data and sound → build/game/
make -f Makefile.pc -j8                                # → build/pc/{hm_headless,hm_sdl,hm_gssim}
make -f Makefile.ps2 -j8 && make -f Makefile.ps2 nmcheck            # → build/ps2/hm_engine.elf
make -f Makefile.ps2 -j8 DEBUG=1 && make -f Makefile.ps2 nmcheck DEBUG=1   # → build/ps2_debug/ (HM_DEBUG: keys, measurements)
make -f Makefile.win -j8                               # → build/win/hm_sdl.exe (SDL2 from tools/fetch_sdl2_mingw.sh)
```

* **The WAD of the Updated port** (for `--wad`, reference only): `python3 -I tools/unpack_wad.py PATH/HotlineMiami_GL.wad` → `raw_dump/wad_assets/` (run it from the root).
* **The GOG edition** gives the same game: `tools/gm7dec/editions.py` brings its data to the Steam form ([EXE_FORMAT.md](EXE_FORMAT.md)). To test both copies, put `HotlineMiami_Original.exe` and `HotlineMiami_GL.wad` from GOG into `raw_dump/gog/`.
* **Music** is the `*.ogg` files of the game folder copied to `raw_dump/music/`; converting them needs `ffmpeg`. Without them `gen` prints a warning and the game has no music. Sound only: `python3 -I tools/gmlc/pack_audio.py` → `build/game/{sfx.bin,music/,gm_sounds.inc}`; `--sound exe` gives effects modelled on the old exe instead of Updated (D-88).
* **Sound on the console** is read from the folder of the ELF: `Makefile.ps2` puts `sfx.bin` and `music/` there (hard links to `build/game`). An ELF copied elsewhere without them runs without sound.
* `make` in the root is a wrapper around `Makefile.ps2` with `nmcheck`; `CRT=1` is a 240p build (D-78).
* Do not edit `tools/run_ps2link.sh` while a game runs through it: bash reads the script from disk as it goes, and the ending (copying the recording) fails.
* `make clean` deletes `build/ps2*/`. Copy input recordings `*.rec` and saves `*.dat` from there to `build/ps2link/rec/` first.
* Another build folder is `OUT=…`; the reference for comparisons is a build of HEAD from `git worktree` (with a symbolic link to `build/game`).
* Sanitizers: `make -f Makefile.pc -j8 OUT=build/pc_asan CC="gcc -fsanitize=address,undefined -fno-omit-frame-pointer"`. `DOUBLE=1` uses the same real numbers as GM.

## 2. Tests and comparisons

| Command | What it checks |
|---|---|
| `python3 -I tools/run_tests.py [-j 10] [substring …]` | all three sets below in parallel, each test in its own process (≈ 2.5 min); a substring selects by "file.Class.method" |
| `python3 -I -m unittest discover -s tools/gm7dec/tests` | the decompiler |
| `python3 -I -m unittest discover -s tools/gmlc/tests` | the transpiler, the runtime, the GS simulator (≈ 6 min; needs `build/game`) |
| `python3 -I -m unittest discover -s tools/tests` | PS2 linking, trimming of recordings, sound: levels, effects, voices and the music buffer on a model of the SPU2 |
| `python3 -I tools/all_rooms.py [--show] [--room NAME]` | all 152 rooms on a PC without crashes; an allowed error needs a proof (`ALLOWED`) |
| `python3 -I tools/gmlc/check_all.py` | parsing of all GML and the list of functions |
| `python3 -I tools/gmlc/refcmp.py [room …] [--frames N] [--bots 1,2] [--save saves.dat] [--rewind 200] [--cover [pattern]]` | **the engine against the reference**: `refgm.py` (Python, `double`, without the transpiler and `src/gm`) runs the original GML by the runner's rules; the bot `refbot.py` plays, and on every frame the whole state is compared: the room, the generator, the order of instances, all their fields and variables. Exe controls. One room, 4000 frames ≈ 20 s; all 152 with two bots for 5000 frames ≈ 20 min. With `--rewind N` the bot enters a room as in the game, knows the boss fights and rewinds the state after a death (up to N times), so it plays levels to the end; the engine gets only the last attempt, from the start. 16 000 frames this way take ≈ 1–5 min per run. The input of a run with a difference is in `build/refcmp/`. The full comparison is described below |
| `tools/scenarios/state_hashes.sh [BINARY]` | the state hash in 7 scenarios against the reference `tools/scenarios/state_hashes.txt` |
| `tools/scenarios/gssim_shots.sh BINARY FOLDER` | 21 frames of the PS2 renderer in the simulator, to `cmp` with the frames of a HEAD build |
| `tools/scenarios/surf_hashes.sh` | hashes of the software surfaces |
| `python3 -I tools/perf/drawcmp.py OLD_TREE` | the game state and every draw call against another tree (`git worktree`), ≈ 1 min |
| `python3 -I tools/perf/scenecmp.py OLD_hm_gssim` | frames of 13 scenes in the GS simulator, ≈ 2 min |
| `python3 -I tools/perf/aheadcmp.py [scene …]` | the frames shown with and without the frame pipeline (D-92), in the GS simulator |
| `python3 -I tools/perf/rooms_hash_cmp.py OLD_hm_headless` | state hashes in all rooms, with room changes and loading a checkpoint |
| `python3 -I tools/floorcheck.py ROOM file.ppm` | the baked floor (`--dump-surf`) against the room's tiles |
| `python3 -I tools/cmp_shots.py pc.ppm gs.ppm` | only for a PC ↔ PS2 pair (it scales); compare two `hm_gssim` frames with `cmp` |

**The full comparison with the reference** is `refcmp.py --bots 1,2 --frames 16000 --rewind 200` (≈ 65 min in 10 processes). With the default keys (4000 frames, no rewinding) two runs of 304 always differ: `rmScoreDetails` bot 1 and `rmHouse1Upstairs` bot 2. The bot jumps there without a level name and a mask file, the game's code fails with an error, and then the reference ends the event while the engine does not. The game has no such path.

## 3. Running on a PC

```bash
./build/pc/hm_sdl --scale 0.75                                      # the game in a window; the keys are at the top of main_sdl.c
./build/pc/hm_sdl --hidden --quiet --autoA 20 --goto 340:rmTrainstationEntrance --exit-after 700 --shot 690:build/shots/a.ppm
./build/pc/hm_headless 1000 --autoA 20 --trace objPlayerMouse --trace-frames 900-950    # logic only
./build/pc/hm_gssim 701 --autoA 20 --quiet --goto 340:rmTrainstationEntrance --shot 690:build/shots/gs.ppm   # the PS2 renderer
tools/run_win.sh --scale 0.75 --record rec1.txt                     # Windows build: a pad works only here (D:\ps2\hm_pc)
```

Controls: `hm_sdl`, Windows and PS2 use PlayStation (D-71); `hm_headless` and `hm_gssim` use the exe's. Replay recordings and scenarios from the PS2 on a PC with `--layout ps`.

### Common keys (`hm_headless`, `hm_sdl`, `hm_gssim`, PS2 `DEBUG=1`; not every program has every key)

| Key | Action |
|---|---|
| `--autoA N` | press × (A) every N frames, to get through the menu |
| `--press A@340,LX=32767@900-930` | scripted input; `LY=32767` is up |
| `--goto F:ROOM` / `F:#INDEX` | jump on frame F (up to 4 times in `hm_gssim` and on the PS2); an index is for the rooms with the same name, `room0` / `room1` |
| `--carry F:ROOM` | go through an exit with the player's state, as in the game |
| `--leave F:ROOM` | leave without help: no enemies, the player stands in the exit, the rest is up to the game; `F:@car` is the end of a level at the car. The test is `test_exits.py` |
| `--story` | play the game by itself: from the menu to the credits, the Biker's ending and back to the menu (≈ 57,000 frames, with `--autoA 20`). The test is `test_story.py`; `hm_gssim` and the HM_DEBUG build have it too |
| `--rec-ver N`, `--dump-vars F` | the rules of input recordings of version N; every variable of every instance in frame F |
| `--gset NAME=VALUE` | a global variable before the jump (`@room` is an index) |
| `--layout ps\|exe` | pad controls |
| `--logo` / `--no-logo` | the Abstraction Games logo (D-94, +128 frames before the menu). In `hm_sdl` and on the PS2 it is on by default, but not with `--goto`, `--press`, `--scenario`, `--autoA`, `--carry`, `--restart-at`, `--room`, `--shot`; in `hm_headless` and `hm_gssim` only with `--logo`; `--replay` follows the `L` line of the recording |
| `--record FILE` / `--replay FILE` | record / replay input (`HMREC 22`; older recordings are replayed with the input rules and runtime semantics of their time) |
| `--save FILE` | the game's save `saves.dat` (masks, levels, weapons, grades) from a file and back to it, `volume.dat` (music volume, mono, resolution) in `FILE.vol`, `trophies.dat` (achievements, D-97) in `FILE.ach`; with `--replay` it is only read. |
| `--restart-at F` | `game_restart` on frame F |
| `--seed N` | the generator's seed; without the key the tools take 0, `hm_sdl` and the PS2 without keys take a random one |
| `--hash-every N` | `shash` lines for `tools/shash_diff.py` |
| `--obj-log LIST\|all` | a log of created and destroyed instances |
| `--gc-stress` | collect strings on every frame |

**Only `hm_headless`:** `--wav FILE` (the mix of the SPU2 model), `--snd-log` (sound commands with their frame), `--hash F0-F1` (one range), `--trace`, `--trace-all`, `--trace-frames`, `--dump F`, `--room`, `--path-stat`, `--mem-stat F`, `--save-at F` / `--load-at F` / `--load-every N:F`, `--room-restart-every N:F`, `--prof F0-F1`, `--selftest`.

**Only `hm_gssim`:** `--shot F:file` (≈ 16 per run), `--bilinear` (bilinear sampling of the GS; off by default, so that shots and hashes stay as before), `--mode 0…6`, `--late` (late DMA), `--ahead 0\|2\|3` (frame pipeline D-92: off, default / always / switching on and off), `--flip-hash N0-N1` (a hash of every shown frame by its number), `--raster-from F` (a long recording: draw only from frame F), `--lang-at F:en` (show this language from frame F: up to then the recording runs in its own, so it does not diverge), `--rtz` (rounding towards zero, as the EE's FPU), `--soft-surf`, `--abin-off` (the alpha plane P on every call), `--frame-stat F0-F1`, `--gsprof`, `--tex-kb`, `--tc-slots`, `--px-log`, `--px-calls`, `--dump-surf F:prefix`, `--surf-hash`, `--dyn-ref`, `--cow-test`, `--no-raster`.

**Only `hm_sdl`:** `--mute`, `--scale`, `--fullscreen`, `--hidden`, `--exit-after N`, `--shot F:file.ppm`, `--shot-refresh N:file.ppm` (also `hm_gssim`).

### Only PS2 `DEBUG=1`

| Key | Action |
|---|---|
| `--mode N` | screen mode: 0 letterbox, 1 cropped 1.75×, 2 letterbox corrected for the TV's proportions, 3 is 240p (D-78), **4 is "whole 2×", the default (D-80)**. It overrides the saved choice; in the game: OPTIONS → RESOLUTION (D-90) |
| `--card SLOT1,SLOT2[,QUESTION]`, `--card-busy F0-F1`, `--card-fail F0-F1:CODE[:SLOT]` (`hm_gssim`) | pretended Memory Cards for shots of the card screen, the icon and messages (`card_demo.c`), for example `--card ours:14,save:3` |
| `--ram-hold KB` (PS2), `--ram-kb KB` (`hm_gssim`) | an artificial shortage of RAM: take a part of the heap / a tile region of the given size |
| `--bench-soft N` | a micro-benchmark of software drawing and a self-check of the fast copies (`blit_selftest`) on the real EE |
| `--quit-exit` | after EXIT GAME really leave to the browser even when started from `host:` (to check leaving in PCSX2). Without the key a game from `host:` prints `quit done` and waits, and `run_ps2link.sh` returns the console to PS2Link |
| `--mc` | saving to the Memory Card (D-91). Without any start keys the card always works, with any other keys only with this one. Together with `--save` the save on the card wins: the game starts from it and updates the file; the file is copied only to an empty card. Then the game writes to both |
| `--scenario NAME` | a scenario from `tools/scenarios/` built into the program |
| `--ff F` | up to frame F without showing anything (≈ 100 frames/s; the screen stands still); around the shots of `--vshot(s)` showing switches on by itself, so the keys can be combined |
| `--hold F` | stop the logic after frame F |
| `--vshot F:file`, `--vshots F0-F1/STEP:prefix` | shots from the console's VRAM; the log ends with `[shot] all done` |
| `--quiet F0-F1`, `--prof`, `--slow US`, `--sample F0-F1`, `--sample-ev OBJECT,TYPE`, `--pcr`, `--gsprof`, `--opt-off BITS` | measurements, see [PERFORMANCE.md](PERFORMANCE.md) |
| `--draw-stats`, `--bench-soft N`, `--kick-kb N` | drawing counters, the micro-benchmark of the rasterizer, the size of the parts of the GS queue; the thousands are the frame pipeline (D-92): `1128` is off, `2128` in heavy scenes (default), `3128` always |

Buttons on the console (only `DEBUG=1`): SELECT + R3 is the measurement line (the key `--no-overlay` hides it from the start, for shots), SELECT + □ is GS time by category, SELECT + △ is the tile cache.

## 4. A real console (PS2Link)

```bash
tools/run_ps2link.sh --args "--goto 340:rmTutorial --autoA 20" --seconds 60           # DEBUG build, start, log
tools/run_ps2link.sh --elf build/ps2_debug/hm_play.elf --seconds 14400 \
    --log build/ps2link/play2.log --args "--record play2.rec --hash-every 600"        # record a game
tools/run_ps2link.sh … --until 'stat f=1260' --reset-after                            # stop at a line of the log
```

* **Network:** the PS2 is `192.168.1.10`, a direct cable to the Windows adapter `Ethernet` with the static address `192.168.1.1/24`. To put the Windows network back as it was: `netsh interface ipv4 set address name=Ethernet dhcp`.
* **Log:** the console sends it over UDP to Windows; `tools/ps2link/udp_relay.py` (Python for Windows) writes the file and passes it on to WSL. The wrapper starts and stops the relay by itself.
* **Files:** `host:` is the folder where `ps2client` was started, that is the folder of the ELF. A recording for `--replay` has to be put there first.
* **Arguments:** ≤ 256 bytes and ≤ 15 items together (the wrapper checks). Longer ones overwrite the engine's memory.
* **PS2Link** is v1.9.1 from USB (`mass:/ps2link/`). One of the newer development builds sometimes did not deliver `reset`, and the console had to be restarted.
* **Between runs** wait ≈ 8 s. Code 124 (timeout) is normal for a game that does not end.
* **Recordings of play** are in `build/ps2link/rec/` (outside git: they cannot be repeated, and `make clean` does not touch them). `python3 -I tools/trim_rec.py old.rec new.rec` cuts out idle time in the menu.
* **Without a PC** see section 5.

The log has these lines every second: `[ps2] stat` (frame time, RAM, `malloc` failures), `[ps2] gs` (fps, GS time), `[ps2] plat` (draw calls), `[ps2] ram` (the gap between the heap and the tiles, `gap_min_kb`), `[ps2] stack` (stack peak), `[snd]` (sound: starts, voices, `underruns` are halves of the music buffer that the file did not fill in time, `late` are frames when the IOP was still busy, `gap` is the longest pause of the music pump in ms: above 171 a repeat is heard, `chunks` are halves of the buffer with music, 5.86 per second). Game errors are `[gm] ERROR`.

## 5. Running without a PC: USB stick and disc image

```bash
tools/copy_usb.sh E                                        # USB stick: E:\HM\ → uLaunchELF: mass:/HM/hm_engine.elf
python3 -I tools/make_iso.py                               # DVD image → build/hotline_ps2.iso (1032 MB); --elf, --no-music, --list
tools/copy_usb.sh --iso E                                  # the same image → E:\DVD\ for OPL
```

The game reads `sfx.bin` and the music from where the ELF was started (`argv[0]`; the rules are in `src/platform/snd/dev_path.h`). From everything except `host:` it first resets the IOP and loads its own drivers (`boot_dev.c`); with an unknown launcher it looks for `mass:/HM/`. The stick is FAT32 or exFAT (exFAT was checked on the console, FAT32 in PCSX2; the old `usbhdfsd` does not see exFAT). The log lines are `[boot]`, `[res]`, `[snd] init`.

**What is on the stick and the disc:** a compressed ELF (`make packed` → `build/ps2/hm_packed.elf`; on the stick it is `hm_engine.elf`), `sfx.bin`, `music/` and **`art.bin`**, the textures used after the logos, which a release ELF does not contain (`EXT_ART`, `res_load.c`). `art.bin` must come from the same build: the game shows a message on the screen if it is missing or foreign. `DEBUG` builds keep everything in the ELF, so a saved `hm_playNN.elf` is complete; `DEBUG=1 EXT_ART=1` → `build/ps2_debug_art/`.

Checking in PCSX2:

```bash
tools/run_pcsx2.sh --iso build/hotline_ps2.iso --seconds 60 --shot build/shots/iso.png        # --boot-rom goes through the BIOS
mkdir -p build/usb/music && ln -f build/ps2_debug_art/hm_packed.elf build/usb/hm_engine.elf && ln -f build/ps2_debug_art/{sfx,art}.bin build/usb/ && ln -f build/game/music/*.hms build/usb/music/
python3 -I tools/make_usb_img.py build/hm_usb.img HM=build/usb                                 # image of a stick, FAT32
tools/run_pcsx2.sh --usb build/hm_usb.img --args "--autoA 20" --seconds 70                    # through tools/ps2boot, like uLaunchELF
```

The reading speed of a stick on the console (over PS2Link; it only reads and does not start the game):

```bash
make -C tools/ps2boot OUT=$PWD/build/ps2boot usbtime
tools/run_ps2link.sh --elf build/ps2boot/usbtime.elf --until '\[usbtime\] done' --reset-after --seconds 150 \
    --log build/ps2link/usbtime.log --args "--bdm mass:/HM/hm_engine.elf mass:/HM/sfx.bin"       # without --bdm: the old drivers, FAT only
```

### Memory Card (D-91)

A start without keys (`tools/run_ps2link.sh --elf … ` without `--args`, USB, release) saves the game to the card: the folder `HOTLINE_PS2`, ≈ 65 KB. Port 1 is tried first, then 2. The `[mc]` lines of the log say which card was found, what was read, and every write. Holding SELECT at start returns to 480i if 240p was saved.

## 6. Builder for Windows

`HotlinePS2Builder.exe` is for a player without Python, WSL and a command line: it finds the game from Steam or GOG, checks the SHA-256 of the exe and the WAD (`core.py: EDITIONS`), extracts the data, compiles the game and writes an `HM` folder for a USB stick or an `.iso` (with a cover if wanted). On a PC with 16 threads it takes 57 s; the archive is 72 MB. There are no game files in it.

```bash
tools/builder/make_dist.sh            # in WSL → D:\ps2\hm_builder\HotlinePS2Builder.zip and stage\HotlinePS2Builder (HM_BUILDER_DL is another folder)
tools/builder/make_dist.sh --stage    # only engine and toolchain, without the .exe
```

* **Contents:** `engine/` has `tools`, `src`, `lang` from git, `recipe.json`, ready `hm_audio.exe` and `hmsnd.irx`; `toolchain/` has the 626 files needed from ps2dev v2.0.0 for Windows (the same release as in WSL) and eight DLLs from MSYS2; `_internal/` is Python 3.14 and Pillow (PyInstaller). Addresses and checksums are in `make_dist.py: PINNED`.
* **The player's guide** is `docs/user/GUIDE.en.md` and `GUIDE.uk.md`; they go into the archive as `.txt` (`tools/builder/guides.py`). After changing one, change the other.
* **The build commands** come from `make -n -B -f Makefile.ps2` (`recipe.py`): the rules of compilation are only in the Makefile. A new command in the Makefile that the recipe does not know is an error of `make_dist.sh`, not a silent loss.
* **The engine's scripts** are run by a console twin, `HotlinePS2Builder-cli.exe --run SCRIPT`; the whole pipeline without a window is `HotlinePS2Builder-cli.exe --cli --usb FOLDER --iso FILE --opl FOLDER --cover FILE.pdf` (each key alone or together). The log is `HotlinePS2Builder.log` next to it.
* **Against a build in WSL** (2026-12-29): the generated code, the sound bank and all music are equal byte for byte; so are 58 of 62 objects (`runtime.o` has two extra instructions in `gm_frame`, the others differ in LTO names), 0 hot functions moved; the compressed data differ (zlib-ng in Python for Windows). The image gets to the menu in PCSX2.
* **The cover** is `python3 -I tools/opl_art.py --steam STEAM_FOLDER --fetch --opl E: --print cover.pdf`: `ART/HMPS_000.01_*.png` (`COV` 140×200, `ICO` 128×128, `BG` 640×480, `LGO`), `CFG/HMPS_000.01.cfg` and a PDF with two A4 pages. The pictures come from the Steam cache or its server (`raw_dump/steam_art`, outside git); without them it draws a cover of its own. If it fails, the build still succeeds, with a warning. There are no Sony marks in the repository or the archive: the strip at the top is plain text, and your own `front.png` and `spine.png` are taken from `raw_dump/logos` (for the builder, the folder `logos` next to it).
* The path to the program may only have Latin letters (otherwise GCC for Windows does not find its files): the builder says so itself.

## 7. Localisation

```bash
python3 -I tools/loc/build_editor.py                       # → build/loc/editor.html: open it in Chrome or Edge, save to lang/uk.po
make -f Makefile.pc gen && make -f Makefile.pc -j8         # a build with the translation; with at least one entry OPTIONS → LANGUAGE appears
python3 -I tools/loc/extract.py --list                     # all lines with their keys and places in the code
python3 -I tools/loc/check.py [lang …]                     # lines wider than their place on the screen, in all languages
python3 -I tools/loc/screens.py [--langs "ru fr"] [--scenes "info mask"] [--mode 4] [--replay RECORDING.rec --every 6]   # what is really on the screen: cropped, overlapping, missing letters
python3 -I tools/loc/pseudo.py                             # a pseudo-translation: the same text in Ukrainian letters
HM_LANG_PO=build/loc/pseudo.po python3 -I tools/gmlc/pack_data.py -o FOLDER     # data with another translation file
```

A new line in a translation is `#` (in the editor also Shift+Enter). It has to be placed by hand only in the name of a part (`rmPart`). Chapter names on the card, chapters in the level select, a new weapon and achievement descriptions are split into two rows by the engine if the translation is wider than the screen (`lang.c: gm_two_rows`); do not put `#` into these names, they also appear in the score line. The editor shows the same wrapping and warns only about what really does not fit. `build_editor.py FILE` writes the page elsewhere; the browser's draft wins over `lang/uk.po`, only what it lacks is taken from the file.

**The languages of Updated (D-105).** French, Portuguese, Spanish, Russian, German, Polish and Japanese are built from `build/extracted/wad_lang.json` and `wad_fonts/` (`extract_all.py` takes them from the copy of the game). `lang/<language>.po` has only what the port lacks or what does not fit: such an entry wins over the port's line. A new language or character belongs in `tools/gmlc/pack_lang.py`: `LANGS` (the language's number in a save; only append), `MENU` (the order in the menu), `INT_CHARS` (128 characters of the six European languages). Each Japanese font has exactly the characters that are drawn with it (`ja_chars`); the generator rejects a word with a kanji that the port's fonts lack.

**Text on the screen** (`screens.py`): `hm_gssim --text-log FILE[:N]` writes every line of text with the matrix "font pixel → view pixel", and the script works out from the atlases where the ink is. All scenes in nine languages take ≈ 1 min, an hour of a recording ≈ 20 s per language. The values of `--mode` are 3 for 240p, 4 for 480i (both show 320 of 399) and 0 for the whole field. An "overlap" of 2–8 pixels is mostly the diacritics of neighbouring menu rows and the layers of titles; look for what English does not have. "Different" means that a text in the game's own letters stands in another place than in English on the same frame (the port does not translate names); only the grade letter after a longer word, "LOCKED" and "pkt" may differ. The list of bonuses in a scene is `--list-add 0:text`. A new overlay for texts that the port leaves in English goes into `hud_anchor.py: BASE_FONTS`.

Keys of all programs: `--lang en|uk|fr|pt|es|ru|de|pl|ja` (works for old recordings too: `--replay play15.rec --lang uk`); `hm_headless --lang-log` prints shown lines without a translation (`[lang] miss`) and characters that the current font lacks (`[lang] no glyph`). In a save the language is the last line of `*.vol`, in a recording the `U` line; in recordings before HMREC 21 the LANGUAGE item switches between English and Ukrainian. Check a translation in a separate copy of the tree: all builds share one `build/game`.

## 8. PCSX2

```bash
tools/run_pcsx2.sh --debug --args "--autoA 20 --goto 340:rmDream1 --hold 700" --seconds 40 --shot build/shots/x.png
tools/run_pcsx2.sh --elf build/ps2_verify_d/hm_engine.elf --turbo 4 --seconds 175 --args "--replay rp.rec --save rp.dat"  # four times faster: memory leaks
tools/run_pcsx2.sh --debug --cards a.ps2,b.ps2 --args "--mc --goto 2:rmMenu"          # cards in both slots (created empty)
```

The profile's memory card is `PCSX2\memcards\hm_card.ps2`, created already formatted by `tools/pcsx2_card.py`; its contents: `python3 -I tools/pcsx2_card.py CARD.ps2 --list` (`--get PATH` writes a file to stdout). To start with an empty card, delete the file.

The script has its own profile, `D:\ps2\hm_engine_profile`: your PCSX2 settings do not change, and only this instance is closed. `--sw` is the software renderer. With `--seconds` the emulator is silent; `--sound` gives sound without time stretching (to compare with `hm_headless --wav`; the output is captured by `tools/audio/win/loopback.cs`, the OpenAL levels of the port by `openal_level.cs` next to it). The emulator does not model the EE cache and GS time, so measure speed only on a console.

## 9. Reverse engineering the runner

* To find a built-in function: `python3 -I tools/gm7dec/find_builtin.py raw_dump/HotlineMiami_Original.exe NAME`; the results are in [GM7_RUNNER.md](GM7_RUNNER.md).
* A disassembler of the runner that names strings, constants and built-in functions is in `build/re_gm7/` (outside git), run it from that folder: `python3 -I d.py f 0xADDRESS` is a function, `d.py x 0xADDRESS` is who refers to it, `d.py s text` finds strings; `m.py NAME` or `m.py 0xADDRESS` is the short form.
* OpenGMK: `https://raw.githubusercontent.com/OpenGMK/OpenGMK/master/<path>`: `gm8emulator/src/game.rs`, `game/{events,movement,draw}.rs`, `instance.rs`, `gml/{value,rand,kernel}.rs`, `render/opengl.rs`, `gm8exe/src/asset/font.rs`.
* Take the behaviour of gsKit from the disassembly of the built ELF (`mips64r5900el-ps2-elf-objdump -d`): the installed version differs from GitHub.
