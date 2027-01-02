# The Updated version: what the port changed

The updated version of the game (Steam "Updated", PlayStation) was made by Abstraction Games: the GML was translated to C++, the engine is PhyreEngine. Here are the numbers and behaviour that differ from the 2012 exe, found by reverse engineering `HotlineGL.exe`. The port's code is not copied: the mechanics are recreated with GML overlays (`tools/gmlc/updated*.py`). Where we deliberately do something else is in [DEVIATIONS.md](DEVIATIONS.md).

Addresses `0x…` without an explanation are functions of `HotlineGL.exe` (PE i386). "Exe" means `HotlineMiami_Original.exe`.

## 1. How to read the port's code

* **Event tables** in `.data` (876 objects, 4 bytes each): Create `0xb8e568`, Step `0xb8f318`, Draw `0xb900c8`, the others through the dispatcher (type, number) `0xb90e78`; room creation code `0xb91c28`.
* **Resources by index** are filled in by `0x4300e0` (objects), `0x8af310` (sprites), `0x708490` (rooms), `0x8ad210` (sounds), `0x42f640` (fonts).
* **Variables:** `0x8cf370(number)` of an instance, `0x407890(number)` global; the numbers share one space. `0x24` / `0x25` are `x` / `y`, `0x26` is `direction`, `0x27` is `speed`, `0x2a` is `my_id`, `0x2b` is `dir`, `0x59` / `0x5a` are `myxspeed` / `myyspeed`, `0x67` is `myspeed`.
* **Functions:** `0x8bd000` is `random` (through `rand()` of MSVCR100), `0x84f100` is `getid`, `0x8bd090` / `0x8bd0d0` are `lengthdir_x` / `lengthdir_y` (a table of sines with 4096 values), `0x8bd140` is `point_distance`, `0x84edb0` / `0x84ee50` are `leftthumb_x(0)` / `leftthumb_y(0)`.
* **Data:** `hotline_localization.bin`, `hotline_rooms.bin`, `hotline_sprites.bin`; the atlases `*.ags.phyre` are RGBA8 at the end of the file, rows from bottom to top. They are parsed by `tools/gm7dec/wad.py`. Of 270 sprites that the player atlas shares with the exe, 266 match pixel for pixel.

## 2. Controls

| Action | Exe (Xbox pad) | Updated on PlayStation, and here |
|---|---|---|
| Walk / aim | left / right stick | the same; walking also with the D-pad |
| Attack, shoot, swing | RT (`gettrigger_r()>20`) | R1 |
| Pick up / throw a weapon | LT (`>50`) or RB | L1 |
| Interact (phone, conversations, items) | LT / RT `>100` | × |
| Finish, human shield | A (`scrKillShield`) | ×; finish also with R1 |
| Look | LB | L2 |
| Lock on | R3 (`scrXboxPlayerLockOn`) | R3 or R2 |
| Put the weapon down | none | ○ |
| Pause | Back | START |
| Restart after death | Start or A | × |
| Menu: choose / back | Start / Back | × / ○ |

The remapping is in `padmap*.c`. Where the role of a button depends on the scene (× interacts, but not in a fight), the place that reads the button decides, not the GML.

**Button icons** are glyphs of the port's fonts (`fntDate` 11×11, `fntScore` 16×16), taken from the copy of the game. PlayStation: 1 ○, 2 ×, 14 L1, 15 L2, 16 left stick, 17 and 21 SELECT, 19 and 20 white ○ and ×, 22 □, 23 START, 24 △, 26 R1, 27 R2, 28 R3. Xbox: 8 is A, 138 is X, 139 is Y, 130 is LB, 131 is LT, 135 is RB, 136 is RT, 140 and 141 are L3 and R3.

**Hint texts** were rewritten by the port. `updated_text.py` builds the table `gm_strings_ps` from the GML strings and the port's English localisation: 68 tutorial lines are matched by position (48 literally, 16 with button marks, 4 reworded); `%ATTACK_CONTROL%` → R1, `%THROW_CONTROL%` → L1, `%AIM_CONTROL%` → L2, `%LOCK_CONTROL%` → R3 / R2.

**The icon above the arrow** `sprArrow` is at the same point as the arrow: the top of the icon is 14 pixels above the arrow's top, the origin is (5, 25). It is drawn only above arrows where the action is ×: not above a weapon (the action is L1), an enemy (R1), the lift and manholes.

**○ puts the weapon down** (`0x73e960`, called from `0x837ce0`):

1. leave if `reload > 0`; remember the weapon and ammo;
2. if something is in the hands: `objWeaponThrow` 8 pixels to the left (`dir + 90`), direction `dir + 70 + random(40)`, speed `1 + random(2)`, `sprite_index = sprPWalkUnarmed`;
3. then the same part as in `scrPlayerPickUp`: the player picks up a weapon on the floor closer than 32 pixels. So ○ next to a weapon is an exchange.

**The red cursor** (`0x5d7d50`, `0x5eb470`, `0x5dd230`, `0x5e6050`): while a target is locked, the main cursor is `c_red`, otherwise `c_white`; the port does not switch on `bm_add` between the shadow and the cursor.

## 3. Movement that follows the stick's tilt

The port's `scrXboxPlayerMove` is `0x83aa50…0x83d8df`. The branch for mask 20, which reverses the controls, is the same with opposite signs.

1. **D-pad:** acceleration of ±0.5 per frame up to ±`myspeed`, like the stick in the exe.
2. **Stick:** `s = myspeed / 32768`; if `point_distance(0,0,leftthumb_x(0),leftthumb_y(0)) > 12000`, then `myxspeed = leftthumb_x(0)·s`, `myyspeed = −leftthumb_y(0)·s`, without acceleration. In the dead zone the components do not change.
3. **Braking** is as in the exe: along x if `−15000 < leftthumb_x(0) < 15000`, along y if `−10000 < leftthumb_y(0) < 10000`, and the D-pad is not pressed in that direction; then the factor `0.98`.

So the speed is proportional to the tilt, and between the dead zone and the braking limits it is kept.

## 4. Looking and locking on

**The camera with the look button** (`0x434d00` `objPlayerMouse`, `0x46c520` `objPlayerBiker`, `0x44e730` `objPlayerShieldMouse` and three more):

* `viewx = objPlayer.x + rightthumb_x(0) · 0.006 · factor`, `viewy = objPlayer.y − rightthumb_y(0) · 0.004 · factor`. A full tilt is 196.6 / 131.1 pixels, and half of the view is 199.5 / 127.5: the player ends up at the very edge. In the exe it is 0.0045 / 0.003, that is 147.5 / 98.3;
* `factor` = 2 with mask 7, otherwise 1; the exe does not have it for a pad. Approaching by 0.1 of the distance per frame is unchanged;
* the cursor (`global.mousex`, `0.009` / `0.006`) is as in the exe.

**Switching the target** (`0x837ce0`, `0x830fb0`; not with a human shield):

* the condition is `|x| > 22500` or `|y| > 22500`, one switch per tilt;
* a ray goes from the current target in the direction of the stick; among those ahead the smallest distance **to the ray** wins (its square < 1e6). If there is nobody, the target stays (`0x8bfde0`);
* twelve objects can be targets: `objEnemy`, `objEnemyIdle`, `objEHideM16`, `objBoss`, `objPanther`, `objMiscEnemy` (these are in the exe too), `objHobo`, `objWorker`, `objEmployee`, `objESubwayStatic`, `objCEO`, `objPlayerBoss`.

**The arrow at the edge of the screen** (`0x860ae0`): if the cursor is outside the view and the target exists, `sprOffscreenLock` (11×11, origin (4, 0)) is drawn where the line from the target to the centre crosses the edge of the view, without the view's rotation.

**Sounds:** `sndLock` after locking on, `sndRelease` when the target is released with the button or by the game itself (`objEnemyFat`, `objInspector`). Switching with the stick is silent.

**The edge of the screen here** (D-87): the port shows the whole view, while the 2× mode (D-80) crops 79 × 31 pixels. So the largest shift up and down is the same share of what is visible: 131.1 · 224 / 255 = 115.1 (in 240p 123.4), to the sides 165. With mask 7 the player is beyond the edge in the port too, so it is not limited.

## 5. Restart in the pause menu

The counterpart of `objPause`: Create `0x5f7950`, Step `0x5f7e60`, Draw `0x5fac60`. There are four items: Resume, Puzzle, **Restart**, Quit.

* **The level's room** is the global `0x26f`. It is set to the current room in Create of the mask menu (`0x5ee633`) and in the creation code of five rooms without this menu: `rmNoodleShop`, `rmHospitalTopFloor`, `rmArcadeDownstairs`, `rmPhoneHomEntranceBiker`, `rmJanitors`. It is forgotten on the title screen and the score screen.
* **Without a room** the item is grey and is skipped.
* **The action** (`0x8c4ef0`) is immediate, without fading: `maskload`, `maskon`, `maskindex`, `loaded`, `paused` = 0; delete `\mask.tmp`; forget the saved persistent rooms and the sprites created during the game; `scrResetScore`; `room` = the level's room; if another song than the level's is playing, start the level's song; full volume.

Here: `updated.py: apply_pause`, `hm_restart_*` (`runtime.c`), `hm_level_song` (`external.c`); the test is `test_pause_menu.py`.

## 6. "STAGE CLEAR" and the puzzle

* **Who counts as alive for "STAGE CLEAR"** (`0x46c6e8`…`0x46c73c`): `objEnemy`, `objKnockedOut`, `objMiscEnemy`, `objBoss`, **without `objECrawl`**; `objPigButcher` also counts those who crawl, as the exe does. The port also leaves out `objEHideM16` and `objEBullet`; here they stay, otherwise a level would be "clear" before the hidden enemies appear.
* **A puzzle letter** reads `check` and `follow` from its own instance, while `myx` / `myy` in finishing moves are global.
* **When a letter is saved:** neither the exe nor the port writes the save when it is picked up. The letter gets into `saves.dat` after the level is completed; a death that returns to a checkpoint and leaving to the main menu take it away. The same happens here.

Here: `updated.py: apply_clear`, `OWN_VARS`; the tests are `test_updated.py`, `test_puzzle.py`.

## 7. Menu

The counterpart of `objTitle`: Create `0x5a6570`, Step `0x5a7ef0`, Draw `0x5ab080`. The contents of the levels are built by `0x85b1b0` (main), `0x85be90` (OPTIONS), `0x85cad0` (VOLUME).

| Level | PC | Consoles |
|---|---|---|
| Main | START GAME · CONTINUE (CHAPTERS when all 20 are open) · LEADERBOARDS · OPTIONS · EXIT GAME | without EXIT GAME |
| OPTIONS | CONTROLS · VOLUME | also SYNC SAVE DATA NOW, SOUNDTRACK CREDITS, on a TV SCREEN SIZE |
| VOLUME | MUSIC n% | the same |

* There are no items "360 GAMEPAD", "ADVANCED", "BACK". "Back" (○ or SELECT): VOLUME → OPTIONS (the volume is saved) → main; in the main menu it does nothing.
* Left / right are called on every frame (in the exe once per tilt), the pace is 1 % per 2 frames. The stick's threshold is 22500 (in the exe 5000…15000).
* The menu sounds have volume 0: the port's menu is silent.
* **CONTROLS** (`0x81d060`, `0x60d140`, `0x610230`): 17 actions: Walk, Aim, Lock, Interact, Punch, Pick Up, Swing, Shoot, Throw, Drop, Finish, Look, Human Shield, Advance, Skip, Pause, Restart. Aim shows the player with an M16 and a white cursor 40 pixels ahead, Lock an enemy with a red one.

Here (D-89): `tools/gmlc/updated_menu.py`. ACHIEVEMENTS (D-97) stands in place of LEADERBOARDS, RESOLUTION (D-90) in place of SCREEN SIZE, the second line of VOLUME is SOUND STEREO / MONO (D-86). After EXIT GAME the console returns to its browser.

## 8. The Abstraction Games logo

* The order of rooms in the port: 97 `rmDevolver` → **171** → 93 `rmDennatonSplash` → 1 `rmMenu`. Room 171 (400×256) has a single object 871 at (192, 128).
* Create (`0x654c70`): `fade` = 0, `amount` = 0, `alarm[0]` = 110, as in `objDevolver`. Draw (`0x654d10`) differs from the Draw of `objDevolver` only in the sprite and the divisor of the scale (768 instead of 786).
* `AG/sprAbstraction` is 1200×768, origin (600, 384), 63 colours, background (234, 234, 222).

Here (D-94) the scale is 1/3, as in the exe for Devolver.

## 9. The save icon

* `savingAnimation.ags` is a 128×64 texture with 11 frames of 27×21: a card is put into a device and green lights go on.
* The pace is 10 frames/s (`0x425a10`), the scale is 3 screen pixels, the bottom right corner is at 0.925 of the width and height. It is drawn while a write is waiting or running; there is no minimum time.
* The port has no choice of a card or slot; the texts are "There is not enough free space to save your progress. You need to free %dKb.", "Failed to save your progress."

Here it is `src/gm/card.c` (D-96).

## 10. Skipping scenes by holding ×

The counter is the same variable `skip` as in the exe: +1 per step while the button is held, 0 when released, the action at 30.

* **A conversation** (`objPhoneConversation`, `0x5be9b0`): the first press moves on, then holding is counted. The difference from the exe is `presstart = 1` in Create: the × that opened the conversation does not move on but **is counted at once**.
* **Dreams** (`objLightingEngine`, `0x6170f0`: `rmDream1`…`rmDream3`) and **the tutorial** (`objTutorialLight`, `0x619df0`): in the exe only the mouse can skip them, in the port a pad can too.
* **Not possible** in either: the two last conversations (`objFinalDialogue`, `objFinalDialogue2`), `rmSequence12c`.

Here: `updated_rest.py: _hold_skip`, `test_hold_skip.py`.

## 11. The tilt of the picture

`view_angle[0] = lengthdir_y(vdist / 160, vdir · 2)` is the same in both: largest on the diagonals, zero on the axes. The difference is in showing it:

* the runner (`0x4a066c`): the angle goes into the "up" vector of `D3DXMatrixLookAtLH`, and with a positive angle the picture turns **counter-clockwise**;
* the port (`0x424490`, `0x8bb8f0`): the angle goes into the matrix of the **camera's position**: the camera turns, and the picture goes **clockwise**.

The port still draws the cursor with `−view_angle` and computes movement in the hospital as `90 − view_angle`, that is, for the old sign. Here it is D-104.

## 12. Languages and fonts

* `hotline_localization.bin` has 10 blocks of 1901 lines: English, French, Italian (empty), Portuguese (Brazil), Spanish, Russian, German, Polish, Japanese and "変更履歴" (empty).
* **A font is chosen by name** (`0x418a20`): Japanese takes `X_JP` if there is one; the other languages except English take `X_INT` if there is one; otherwise `X` itself. There is neither `_INT` nor `_JP` for `fntChapter`, `fntPart`, `fntBands`, `fntCredits`, `fntCredit`, `fntCreditList`, `fntTopic`, `fntGrade`, `fntGradeSmall`, `fntQuestion`, `fntAnswers`, `fntWarning`: chapters, parts, bands and credits are English in all languages.
* **Three fonts exist only in the port:** `fntLevelSelect` for the chapter and name in the level select, "… CHAPTER" on the card and mask names (hollow letters in all languages); `fntFeatsBig` for the large name of a bonus; `fntBikerCredits` for the credits of `objBikeEnding`.
* `_INT` is one set of characters for six languages (without the Ukrainian "є", "і", "ї", "ґ"), `_JP` has 1018 characters.
* The port aligns the details of a chapter (`0x600150`) to the left edge X = 550 + addx · 3.3; the exe centres them by the English words.
* A line of dialogue is two rows of the table in succession, and the sentence is sometimes divided between them differently than in English: take them as a pair (`tools/loc/port.py: Port.pair`).

## 13. The sound of effects

The files `Sounds/*.wav` and the volume numbers of the shared sounds are the same as in the exe (67 of 67). The difference is in the engine:

| | Exe (DirectMusic, [GM7_RUNNER.md](GM7_RUNNER.md), section 12) | Port (OpenAL, `0x428260`) |
|---|---|---|
| Volume of a resource | `volume · 9600 − 9600` hundredths of dB: 0.87 → −12.48 dB | `AL_GAIN = volume / 100`, linear: 0.87 → −1.21 dB |
| Output level | mono −7.10 dB per channel, stereo −4.10 | mono **−3.01**, stereo **0.00** (measured: `tools/audio/win/openal_level.cs`, `loopback.cs`) |
| Repeated start | a new voice over the previous ones | one voice per sound: the old one is cut |
| Effects | chorus on `sndGlass2`, flanger on `sndCarEngine` | none |
| Sample rate | 22,050 Hz, every second sample without a filter | 44,100 Hz |

Compared with the music the effects are louder in the port: `sndM16` by 4.1 dB, `sndHit` by 13.6, `sndCut1` and `sndPickupWeapon` by 15.4, `sndGlass2` by 22.2. Here (D-88) the port's model is used except for the rate: the SPU2 has only 2 MB, and the bank at 22,050 Hz already takes 1879 KB.

## 14. A full comparison of the port's code with the GML

**Method.** The port was built without optimisation, so a symbolic execution of the machine code gives back lines that look like GML. They were compared with `build/extracted` line by line: ≈ 92 % of 43,500 matched; the rest was looked through.

**The port's new objects** are not needed on the PS2: 870 and 873 are the leaderboards, 871 is the logo, 872 is the dance floor as one packet, 874 is the Vita touch screen, 875 is a hint about the PS4 touchpad. The "white" sprites 1486–1503 replace `d3d_set_fog`, with the same look.

### Mask 26

Russell ("Russell", "Raging Bull") exists only on PlayStation: `objSecretMask` with `image_index` 26 (`0x584460`) in `rmAlley` (368, 285).

* **The background** (`0x5eccc0`) is `merge_color(c_red, c_black, …)` instead of `merge_color(c_fuchsia, c_aqua, …)`.
* **Blood** is as with mask 22. Vomit is `sprCowMask`.
* **Sprites and tiles** are drawn by the shader `CowMaskFP`: `color = tex · blend`, `t = 0.3 r + 0.59 g + 0.11 b`, `w = 0.15 t / (0.15 − t + 1)`, the result is the grey `w`. Tiles with depth > 0 are inverted: `w < 0.5 → 1 − w`. Rectangles, surfaces and text do not change.
* **In colour** stay the blood and the interface: the list of sprites is in `0x41c290`, here in `src/gm/cowmask.c`.
* **Noise** (`0x8c1730`) replaces the scan lines: `sprCowNoise` tiled over the whole view, opacity 0.055, a counter of +0.25 per frame, with every whole number another frame and a new random place.
* The PC build does not show when the port switches the shader on; the condition of the rest of the code is taken: `maskindex = 26` and `maskon` (D-99).

### Achievements

There are 35: the names and descriptions are lines 1755–1834, and one of them is "Trophy Addict" for having all the others. Counters (`0x8b89e0`): windows 200, dogs 99, deaths 1000, kills 1989, rides 60.

* `ACH_SEWER_ALLIGATOR` only with `masks[22] = 1`.
* `ACH_THATS_IT` and `ACH_THAT_IS_IT` are given by every ending of the epilogue, in the exe only together with a new mask (18, 20).
* `ACH_GET_A_LIFE` is A+ in all chapters except the four without a grade (12, 15, 18, 19).
* The platform shows the message. The icons are on Steam: JPEG 64×64, that is pixel art of 32×32 enlarged twice.

### Other changes of the logic

Carried over by the overlay `tools/gmlc/updated_rest.py` and `src/gm/updrest.c`; the scenes are in `test_updated_rest.py`.

| What | Port | Compared with the exe |
|---|---|---|
| Points for knocking out | flags of the enemy (`0x447410`, `0x447450`): punch 1, door 2, thrown weapon 4, picking up a weapon when alarmed 8, ricochet 16 | in the exe the same enemy gives points for every hit. The flags go enemy → body → enemy |
| A knocked out `objEnemySit` | `0x5377d0` | gets up as `objEnemy` |
| A shot next to a wall | `0x72a920`: a line of 24 pixels in steps of 4, angle 7 (double barrel 7 and −3; the pig mask 18) | in the exe one point at 12 pixels |
| The Biker's cleaver | `0x55a800`, `0x55e810`, `0x5571d0` | reaches 16 pixels only when the 8 pixels ahead of the player are free; at close range always |
| Glass and a human shield | `0x44e730` | breaks from a shot with the shield, not from walking |
| An enemy looks for a weapon | `0x786cd0`, `0x7893e0` | not through `objHorBarrier` / `objVertBarrier` |
| Patrolling and wandering | `0x773790`, `0x772670` | turning back from a wall 4 steps ahead |
| The weapon in the hands | `0x742bc0`, `0x801510` | frames of finishing moves give their own weapon; the random weapon of someone who sits or smokes has 24 / 6 / 2 rounds, and in `rmTrainstationEntrance` it is only a melee one |
| Mask 10 (ammo × 1.33, rounded up) | `0x8ab0c0`, `0x5d7be0`, `0x5d47f0`, `0x84bbd0` | also works after choosing the mask, and on weapons from doors and the police |
| Pause | `0x84bac0` | not while the player is getting on the motorcycle |
| The last boss | `0x69a3e0` | `objLevelComplete` appears when the bullet is gone and the player is alive, not on the frame of the shot |
| Fight labels | `0x8238d0` | the ammo is also visible while the player holds a human shield |
| Tutorial hints | `0x434d00`, `0x721950`, `0x73f960` | each is visible until the player has done it; a checkpoint does not undo this |
| The text in houses | `0x829110` | a black label and colours as in a fight |
| A bullet during a finishing move | `0x642a40` | hits the player; in the exe it flies through the one who finishes |
| Death from a blow during a finishing move | `0x744b40` | the enemy stays, and a policeman stays a policeman; the exe loses them |
| Mask 6 in `rmPoliceHQFloor1` | `0x801820` | a night stick, not a knife |
| The Biker's knife | `0x8318a0` | appears next to the player; after taking a mask `reload = 30` |
| Crawling enemies and doors | `0x538010`, `0x575030` | doors go back to what they were; the exe unlocks the locked ones |
| A blow to the throat | `0x725cc0` | a weapon that did not exist disappears at once |
| The hospital | `0x5e5c20` | after recovering the dizziness starts from 0 |
| The duel with the Biker | `0x5764c0`, `0x5769b0` | the floor at the start of the duel comes back after a death |
| `objPlayerBikerKick`, `objBikerSushi` | `0x6d4f10`, `0x6d2b40` | after winning also `objGoToCar` |
| The sewer | `0x4ee430`, `0x4ee3c0`, `0x6e2880`, `0x6e2dd0`, `0x480380`, `0x4a7c30` | the arrow is there during a blow with the crowbar too; the crowbar falls only when it is in the hands; the mask stays on the player |

### Line-by-line comparison

Smaller changes found by comparing line by line; `hm_upd(22)` switches them on.

| What | Port | Compared with the exe |
|---|---|---|
| A chase when the player is seen through furniture or glass | `0x7844d0` | the exe finds a new path every 20 frames; in the port the enemy follows the old one to its end |
| There is no path to the player | `scrDogStep`, `scrEFatStep`, `scrHoboStep` and others | the enemy gives up the chase, in the exe it stands still in it |
| The homeless man | `0x77b5c0`, `0x554d70`, `0x555b50` | goes back to his place only if he has not just noticed the player; a thrown weapon knocks him down |
| An enemy's double barrel | `0x78d050` | `sndDoubleBarrel`, not `sndShotgun` |
| Mask 20 (reversed movement) | `0x765fe0`, `0x83aa50`, `0x83d8e0` | only while the mask is on |
| The briefcase | `0x843930` | cannot be taken in the middle of a blow |
| PhoneHom employees | `0x55a800`, `0x5571d0`, `0x55e810` | calm down when the player is out of sight |
| The metro passenger | `0x562920`, `0x565230` | also dies from a bullet and a thrown weapon |
| Doors | `0x4dd1a0`, `0x4dfd90`, `0x4e5c60`, `0x4e8530` | are also opened by the doctor and the boss on the motorcycle |
| After the player's death | `0x527b80`, `0x514700` | wandering enemies do not freeze |
| Small things | `0x544db0`, `0x6814f0`, `0x6d36d0`, `0x4f7f70`, `0x6561c0`, `0x6e8d70` | a stuck dog looks for a place 8 pixels away, not 4; the waiter turns in front of a wall; the cook notices the Biker only at the counter; a lift in a room without the player is three walls, not a solid block; the mask falls at the start of vomiting |
| The levels HIGHBALL and EXPOSED | `0x805aa0`, `0x814240`, `0x807cb0`, `0x81c0a0` | a score screen, a grade and a record follow them; the exe goes straight back to the menu. Here two new lines are at the end of `saves.dat`, so old saves are read as before |
| Choosing a chapter | `0x603a30`, `0x600150` | details for the bonus levels too; no question about the intro in the hospital and on bonus levels |

### Not carried over

* Leaderboards, the cloud, the Vita touch screen, the PS4 touchpad, wide screen, hints that depend on the type of pad.
* `rmBikeEnding`: it is wider in the port, and the credits are longer, 180,000 ms instead of 145,000 (D-98).
* `scrLook` (`0x8c2e30`): the result is the same, only the phase of the points on the ray differs, by 4–8 pixels.
* `objSitCushion` (a mark on the floor), `objSacrifice` (a restart with `R`, unreachable), `objCrocodileMan` (creating the player as a precaution), the limit of particles in `objExplosion`: they do not affect the game.
* `objHospitalTransition` `0x5ca920`: the port writes `highscore[12] = 15` where the exe has `grade[12]`; the names of the variables are uncertain.
