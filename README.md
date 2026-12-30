# Hotline Miami for PlayStation 2

*[Українською](README.uk.md)*

An unofficial, non-commercial fan port of Hotline Miami (2012) to the PlayStation 2, written in C with PS2SDK and gsKit.

**There are no game files here.** You build the PS2 version from your own copy of Hotline Miami bought on Steam.

This project has no connection with Dennaton Games, Devolver Digital, Abstraction Games or Sony.

## State

The author has played the game on a real console from the start to the credits. It has:

- all levels, the epilogue and both bonus levels;
- the controls and gameplay changes of the updated Steam version;
- music, sound, vibration, saving to a memory card, achievements inside the game;
- nine languages: English, French, Portuguese, Spanish, Russian, German, Polish, Japanese, Ukrainian;
- 480i, or 240p for tube TVs.

On a real console it averages 59 frames per second, measured over 4.5 hours of play.

## How to play

There is a [builder for Windows](https://github.com/Telvin7632/hotline-miami-ps2/releases) that needs no programming tools. It takes your Steam copy and makes a folder for a USB stick or a disc image. The guide covers everything from building to common problems: [docs/user/GUIDE.en.md](docs/user/GUIDE.en.md).

You need Hotline Miami from Steam (Windows version) and either a PS2 that can run homebrew or the PCSX2 emulator.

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
cp "<Steam>/steamapps/common/hotline_miami/HotlineMiami_Original.exe" raw_dump/
cp "<Steam>/steamapps/common/hotline_miami/"*.ogg raw_dump/music/
python3 -I tools/unpack_wad.py "<Steam>/steamapps/common/hotline_miami/HotlineMiami_GL.wad"
python3 -I tools/gm7dec/steam_icons.py --fetch   # achievement icons, from Steam's public server
tools/build_all.sh                  # data, code, tests, PC and PS2 builds (--no-ps2: PC only)
./build/pc/hm_sdl --scale 0.75      # the game in a window
```

The console program is `build/ps2/hm_engine.elf`. Everything about running and testing it is in [docs/TOOLS.md](docs/TOOLS.md).

## Documents

The developer documents and code comments are in Ukrainian.

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how the code is organised, memory budgets, rules
- [docs/TOOLS.md](docs/TOOLS.md): building, tests, running on a PC, PCSX2 and the console
- [docs/DEVIATIONS.md](docs/DEVIATIONS.md): every known difference from the original and its reason
- [docs/PITFALLS.md](docs/PITFALLS.md) and [docs/PERFORMANCE.md](docs/PERFORMANCE.md): lessons about the PS2 and measurements
- [docs/GM7_RUNNER.md](docs/GM7_RUNNER.md), [docs/EXE_FORMAT.md](docs/EXE_FORMAT.md), [docs/UPDATED_PORT.md](docs/UPDATED_PORT.md): research notes

## Reporting problems

Open an issue and say how you started the game, which level it was and what you were doing. Do not attach game files, disc images or the built game.

## Licence

Copyright (C) 2026 Telvin7632. The code is under the GNU General Public License, version 2 only: see [LICENSE](LICENSE). Parts by other people are listed in [THIRD_PARTY.md](THIRD_PARTY.md).

The licence covers this project, not Hotline Miami. The game, its art, music and text belong to their owners. Short quotes of the game's scripts appear where a patch has to find its place in them.
