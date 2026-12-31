# Input scenarios for measurements

*[Українською](README.uk.md)*

Lines for `--press` (`hm_headless`, `hm_gssim`, a PS2 `DEBUG=1` build through `tools/run_pcsx2.sh --args`).

* `tutorial_combat.txt` is the tutorial with a fight (PS controls; on a PC together with `--layout ps --autoA 20`, on the PS2 the PS controls are the default): walking up to the enemies, blows with R1 every 25 frames, moving left / right / down, blood and bodies.
  Example (PS2): `tools/run_pcsx2.sh --debug --args "--autoA 20 --scenario tutorial_combat --slow 16600 --hold 2400" --seconds 55`
  **On the PS2 pass a scenario only as `--scenario NAME`** (built into the `DEBUG=1` build, `src/platform/ps2/scenarios.S`): the argument buffer of ps2sdk's start code is 256 bytes for all arguments, and a longer `--press` overwrites the engine's memory (in the log: `[ps2] ERROR args_bytes=…`). On a PC use `--press "$(cat tools/scenarios/tutorial_combat.txt)"`.
* `metro_kill.txt` (exe controls, the default of `hm_headless` / `hm_gssim`), `metro_kill_ps.txt` (PS controls, the default on the PS2), `metro_death.txt` (without triggers, the same for both) are the first room (test `test_first_room.py`). Run them with `--goto 340:rmTrainstationEntrance` **without** `--autoA` (× is pressed explicitly: the menu until 390, later × finishes or restarts).
  Event by event: `--obj-log objPlayer,objEnemy,objKnockedOut,objDeadBody,objWeapon,objWeaponThrow,objPlayerDead`.
  PS2: `tools/run_pcsx2.sh --debug --args "--goto 340:rmTrainstationEntrance --scenario metro_kill_ps --obj-log … --hold 900" --seconds 32`.
* `alley_hobo.rec`, `od4.rec` are recordings of real play (PS controls): a fight on the lower floor of the metro and the Overdose fight. They are the input of `state_hashes.sh` and `tools/perf/abab.sh`; to run on the console a recording must be in the folder of the ELF.

# State hashes

* `state_hashes.sh [BINARY]`: 7 scenarios of `hm_headless` against the reference `state_hashes.txt`; exit code 1 means a difference.
* `surf_hashes.sh`: hashes of the software surfaces (the base against a new build).

# Comparing frames

* `gssim_shots.sh BINARY FOLDER`: a set of `hm_gssim` frames (the tutorial fight, also with `--late` / `--rtz`, the metro, the dream room, the logos, the menu) to check an "optimisation without changing the picture": the same set from a HEAD build and from the new one, compared with `cmp`.
  On the EE use PCSX2 shots with `--hold` or a hash of the software surfaces: `--surf-hash 1168-1172,1478-1484,1819-1825,2093-2100,2400-2400` (the lines `[ps2] surfhash`), compared between builds.
