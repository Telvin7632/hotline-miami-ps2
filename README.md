<p align="center"><img src="docs/images/banner.png" alt="Hotline Miami on a CRT TV: an unofficial native PlayStation 2 port" width="100%"></p>

# Hotline Miami for PlayStation 2

<p>
  <img src="https://img.shields.io/badge/platform-PlayStation%202-ff2896" alt="platform: PlayStation 2">
  <img src="https://img.shields.io/badge/language-C-00b4c8" alt="written in C">
  <img src="https://img.shields.io/badge/game-9%20languages-ffb43c" alt="the game speaks 9 languages">
  <img src="https://img.shields.io/badge/licence-GPL--2.0--only-8a4fff" alt="licence: GPL-2.0-only">
</p>

*[Українською](README.uk.md)*

An unofficial, non-commercial fan port of Hotline Miami (2012) to the PlayStation 2, written in C with PS2SDK and gsKit.

**There are no game files here.** You build the PS2 version from your own copy of Hotline Miami bought on Steam or GOG.

This project has no connection with Dennaton Games, Devolver Digital, Abstraction Games or Sony.

<table>
  <tr>
    <td><img src="docs/images/metro.png" alt="the first level, the metro" width="280"></td>
    <td><img src="docs/images/club.png" alt="a fight on the dance floor" width="280"></td>
    <td><img src="docs/images/menu.png" alt="the main menu" width="280"></td>
  </tr>
  <tr>
    <td><img src="docs/images/masks.png" alt="choosing a mask" width="280"></td>
    <td><img src="docs/images/fight.png" alt="a fight on the lower floor of the metro" width="280"></td>
    <td><img src="docs/images/dialogue.png" alt="a conversation in the hospital" width="280"></td>
  </tr>
</table>

The pictures are frames of the PS2 version in its usual 480i mode.

## State

The author has played the game on a real console from the start to the credits. It has:

- all levels, the epilogue and both bonus levels;
- the controls and gameplay changes of the updated Steam version;
- music, sound, vibration, saving to a memory card, achievements inside the game;
- nine languages: English, French, Portuguese, Spanish, Russian, German, Polish, Japanese, Ukrainian (the GOG copy has no Japanese);
- 480i, or 240p for tube TVs.

The game targets 60 frames per second. On a real console it averages 59, measured over 4.5 hours of play.

## Differences from the PC version

**Picture**

- **You see a smaller part of the level**: 320×224 of the game's 399×255 pixels, about 80 % of the width and 88 % of the height. In return every pixel of the game is exactly 2×2 pixels of the screen, so the picture stays sharp. In 240p you see a little more, 320×240. Hold L2 to look further.
- The score, the labels and the text are moved to the visible part. Some long texts are smaller or take two lines.
- 4:3 and 60 Hz only, also on PAL consoles. No widescreen and no 480p.
- A few effects are simpler: the smoke behind the credits, for example, is drawn at a lower resolution.
- In the busiest scenes the picture may come one frame (1/60 s) later after you press a button.

**Sound**

- The effects are stored at 22 kHz, as in the 2012 version, not at 44 kHz as in the updated one: the console has little sound memory. The music is complete.
- There is a stereo or mono choice.

**Controls and saves**

- DualShock 2 only, with the PlayStation controls of the updated version. No keyboard and mouse.
- The game saves to a memory card. Saves from the PC cannot be used.
- No leaderboards and no cloud saves. The achievements are inside the game and do not reach Steam.

**Added**

- Ukrainian language and the 240p mode.
- The mask Russell, which the updated version has only on PlayStation.
- The bonus level EXPOSED is always open.

The complete list, with the reason for every difference: [docs/en/DEVIATIONS.md](docs/en/DEVIATIONS.md).

## How to play

There is a [builder for Windows](https://github.com/Telvin7632/hotline-miami-ps2/releases) that needs no programming tools. It takes your copy from Steam or GOG and makes a folder for a USB stick or a disc image. The guide covers everything from building to common problems: [docs/user/GUIDE.en.md](docs/user/GUIDE.en.md).

You need Hotline Miami from Steam or GOG (Windows version) and either a PS2 that can run homebrew or the PCSX2 emulator.

Please do not publish or share built games or disc images: they contain the game.

## How it works

The game logic is not rewritten by hand.

1. `tools/gm7dec` reads `HotlineMiami_Original.exe`, a GameMaker 7.0 game, and extracts its scripts, sprites, rooms and sounds.
2. `tools/gmlc` applies the changes of the updated version and translates the GML scripts to C.
3. `src/gm` is a runtime that behaves like the GameMaker 7.0 runner. `src/platform/ps2` draws with the Graphics Synthesizer and plays sound on the IOP.

An independent Python interpreter of the same scripts plays every room with two bots and compares the complete game state with the port on every frame.

## Building from source

You need Linux or WSL, Python 3 with Pillow, GCC, SDL2 and ffmpeg. For the console you also need [ps2dev](https://github.com/ps2dev/ps2dev) in `/usr/local/ps2dev`.

```bash
mkdir -p raw_dump/music
GAME="<Steam>/steamapps/common/hotline_miami"     # or the folder of the GOG copy
cp "$GAME/HotlineMiami_Original.exe" raw_dump/
cp "$GAME/"*.ogg raw_dump/music/
python3 -I tools/unpack_wad.py "$GAME/HotlineMiami_GL.wad"
python3 -I tools/gm7dec/steam_icons.py --fetch   # achievement icons, from Steam's public server
tools/build_all.sh                  # data, code, tests, PC and PS2 builds (--no-ps2: PC only)
./build/pc/hm_sdl --scale 0.75      # the game in a window
```

The console program is `build/ps2/hm_engine.elf`. Everything about running and testing it is in [docs/en/TOOLS.md](docs/en/TOOLS.md).

## Documents

Each document also exists in Ukrainian, in [docs](docs/). Comments in the code are in Ukrainian.

- [docs/en/ARCHITECTURE.md](docs/en/ARCHITECTURE.md): how the code is organised, memory budgets, rules
- [docs/en/TOOLS.md](docs/en/TOOLS.md): building, tests, running on a PC, PCSX2 and the console
- [docs/en/DEVIATIONS.md](docs/en/DEVIATIONS.md): every known difference from the original and its reason
- [docs/en/PITFALLS.md](docs/en/PITFALLS.md) and [docs/en/PERFORMANCE.md](docs/en/PERFORMANCE.md): lessons about the PS2 and measurements
- [docs/en/GM7_RUNNER.md](docs/en/GM7_RUNNER.md), [docs/en/EXE_FORMAT.md](docs/en/EXE_FORMAT.md), [docs/en/UPDATED_PORT.md](docs/en/UPDATED_PORT.md): research notes

## Reporting problems

Open an issue and say how you started the game, which level it was and what you were doing. Do not attach game files, disc images or the built game.

## Licence

Copyright (C) 2026 Telvin7632. The code is under the GNU General Public License, version 2 only: see [LICENSE](LICENSE). Parts by other people are listed in [THIRD_PARTY.md](THIRD_PARTY.md).

The licence covers this project, not Hotline Miami. The game, its art, music and text belong to their owners. Short quotes of the game's scripts appear where a patch has to find its place in them.
