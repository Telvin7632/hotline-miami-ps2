# Hotline Miami for PlayStation 2: guide

This is an unofficial, non-commercial fan port. It has no connection with Dennaton Games, Devolver Digital, Abstraction Games or Sony.

You build the PS2 version yourself, from your own copy of the game. The builder contains no game files.

## What you need

- **Hotline Miami from Steam or GOG**, the Windows version, installed. The builder checks two files, `HotlineMiami_Original.exe` and `HotlineMiami_GL.wad`. A modified game or another version will not pass the check. The GOG copy has no Japanese; everything else is the same.
- **A PC with 64-bit Windows 10 or 11** and 4 GB of free disk space.
- **One of these to play on:**
  - a PlayStation 2 that can run homebrew (for example, with Free McBoot) and a USB stick with 1.2 GB of free space;
  - the PCSX2 emulator with a BIOS from your own console.
- **A DualShock 2 controller.** You aim with the right stick.
- **A PS2 memory card** with about 70 KB free, if you want to keep your progress.

## Building

1. Unpack the whole archive, for example to `C:\HotlinePS2Builder`. The path must contain Latin letters only.
2. Run `HotlinePS2Builder.exe`. If Windows shows "Windows protected your PC", choose **More info**, then **Run anyway**: the program is not signed, so Windows does not know it.
3. The game folder is found automatically. If it is not, pick it yourself: in Steam, right-click the game, then **Manage**, **Browse local files**. In GOG Galaxy, open the game, then **Manage installation**, **Show folder**.
4. Choose what you will play from:
   - **USB stick**: the `HM` folder for uLaunchELF / wLaunchELF;
   - **Disc image (.iso)**: for PCSX2, Open PS2 Loader or a DVD. You can add to it:
     - a cover, a background and game info **for Open PS2 Loader**;
     - a **case cover and disc label** to print, as a PDF file.
5. Press **Build**. It takes about a minute on a fast 16-thread PC and longer on a slower one.

The builder sends nothing anywhere. It may only download the achievement icons and the pictures for the cover from Steam's public server, if they are not on your PC yet.

## Playing from a USB stick

1. Format the stick as FAT32. exFAT works too, but only if your version of uLaunchELF / wLaunchELF can read it.
2. In the builder, choose the stick itself. You will get a folder `HM` with `hm_engine.elf`, `art.bin`, `sfx.bin` and the folder `music`. All of them are needed.
3. Put the stick into the console, start uLaunchELF / wLaunchELF, open `mass:/HM/` and run `hm_engine.elf`.

After building a new version, copy the whole folder again. Files from different builds do not work together, and the game will say so on the screen.

## Playing in PCSX2

Start the `.iso` like any other game. If you have no memory card in the emulator yet, create one in its settings.

## Open PS2 Loader and burnt discs

The image is a normal PS2 DVD image. On a real console it has been tested in Open PS2 Loader with the image on a hard drive. A burnt DVD has not been tested yet. The USB folder for uLaunchELF has.

**Open PS2 Loader.** Tick "For Open PS2 Loader" in the builder and choose the stick itself. You will get:

- `DVD/HMPS_000.01.Hotline Miami.iso`: the game; keep the name, Open PS2 Loader recognises the game by it;
- `ART`: the cover, the background, the disc and the logo; to see them, switch on cover art in the settings of Open PS2 Loader;
- `CFG`: the game info. Your own settings for the game in this file stay.

**The cover to print** is the file `Hotline Miami - cover.pdf` next to the image. Print it on A4 at 100 %: the first page is the insert for a DVD case (273 × 183 mm), the second is the disc label (117 mm). To have your own lettering in the black strip at the top instead of plain text, make a folder `logos` next to the builder and put PNG pictures with a transparent background there: `front.png` for the cover, `spine.png` for the spine.

## Controls

- **Left stick or D-pad**: walk
- **Right stick**: aim
- **R1**: punch, swing, shoot
- **L1**: pick up a weapon, throw it
- **Circle**: put the weapon down next to you
- **Cross**: finish an enemy on the ground, take a human shield, answer the phone, take story items, next line of dialogue, restart after death
- **Hold Cross**: skip a scene
- **L2**: look further
- **R2 or R3**: lock on to a target; the right stick then switches targets
- **Start**: pause

In menus: D-pad or left stick to move, Cross to select, Circle to go back. The full list is in the game: OPTIONS → CONTROLS.

## Settings in the game (OPTIONS)

- **LANGUAGE**: English, French, Portuguese, Spanish, Russian, German, Polish, Japanese (not in the GOG copy), Ukrainian.
- **RESOLUTION**: 480I for any TV, 240P for old tube TVs. Some modern TVs do not show 240p. If the screen goes black, restart the game and hold **Select** while it starts: 480i comes back.
- **VOLUME**: music volume, stereo or mono.
- **MEMORY CARD**: which slot to save to.

## Saving

The game saves by itself when you finish a level. While the icon in the bottom right corner is moving, do not take the card out or switch the console off.

The save is the folder `HOTLINE_PS2` on the memory card. Newer versions of the port keep reading it. Saves from the PC version cannot be used.

## Questions

**Does it work on a PAL console?** Yes, but the picture is always 60 Hz, as in the original game. The TV must accept a 60 Hz signal; almost all of them do. If the picture is black and white, use a component or RGB cable.

**The builder says this is a different version of the game.** In Steam: **Properties**, **Installed Files**, **Verify integrity of game files**. In GOG Galaxy: **Manage installation**, **Verify / Repair**. If you have mods, remove them first.

**The builder says the path has non-Latin letters.** Move the whole folder to `C:\HotlinePS2Builder`.

**My antivirus complains.** The builder unpacks a compiler and runs it, and some antivirus programs do not like that. Check that you downloaded it from the original page.

**The game says ART.BIN NOT FOUND or ART.BIN IS FROM ANOTHER BUILD.** Copy the whole `HM` folder again.

**The screen freezes for a moment when I restart a level.** That is normal: the console redraws the blood on the floor.

**What is not there?** Keyboard and mouse, leaderboards, cloud saves, widescreen and 480p.

**Is it the original game or the updated one?** The updated Steam version: its controls, its changes to the gameplay and its languages. Achievements are inside the game, in the main menu. They do not reach Steam.

## Reporting a problem

- **The builder failed:** send `HotlinePS2Builder.log`, it is next to the program. It can contain the path to your folders, so look through it first.
- **Something is wrong in the game:** tell us the level, what you were doing, whether it happens again, how you started the game (USB, PCSX2, a disc), the language, and 480i or 240p. A photo or a short video of the screen helps a lot.

Please do not send or publish the built game, the `.iso` or any files of the game. Everyone builds it from their own copy.
