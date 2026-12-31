# Measuring, and checking an "optimisation without side effects"

*[Українською](README.uk.md)*

The procedure and the rules are in [docs/en/PERFORMANCE.md](../../docs/en/PERFORMANCE.md). All scripts run from the repository root.

| Script | What it does |
|---|---|
| `abab.sh TAG A.elf B.elf` | ABAB of two ELFs on a real PS2 (PS2Link): the Overdose fight `od4`, the metro, `rmHouse4Right`; logs are `build/ps2link/TAG_SCENE_{A1,B1,A2,B2}.log` |
| `[VER="18 19"] replay.sh [-e "keys"] A.elf [B.elf …]` | a short recording of play (by default `disco2`, a fight on the dance floor) on a real PS2: `ee_avg`, fps, whether the hashes match the recording; ≈ 80 s per run |
| `stamp.py LOG SECONDS` | when the log lines appeared after loading the ELF, that is, the start time (next to `run_ps2link.sh`) |
| `fights.sh A.elf B.elf` | the three fights of `abab.sh`, one run each, ≈ 8 min |
| `drawcmp.py OLD_TREE [NEW]` | PC: the game state and every draw call in all rooms and recordings, ≈ 1 min |
| `scenecmp.py OLD_hm_gssim [NEW] [scene …]` | GS simulator: frame hashes of 13 scenes, ≈ 2 min |
| `aheadcmp.py [scene …]` | GS simulator: the frames shown with and without the frame pipeline (D-92), 13 scenes and recorded fights |
| `pipe_log.py LOG [F0 F1]` | console log: fps, missed vsyncs and the frames where they happened |
| `abcmp.py TAG` | summary of the `abab.sh` logs: the difference of `ee_avg` by windows, noise, matching state hashes |
| `rtasm.sh FILE.c PREFIX [flags]` | the assembly of a runtime / platform file with the flags of `Makefile.ps2`: `PREFIX_d.s` (DEBUG) and `PREFIX_r.s` (release) |
| `asmcmp.py OLD.s NEW.s` | which functions have changed (labels are normalised, pinning wrappers are matched with GCC's names); `HOT` means that it is in `hot_funcs.txt` |
| `nmcmp.py OLD.elf NEW.elf` | moved symbols: 0 hot ones are allowed, data must keep their phase modulo 4 KB |
| `ramlog.py LOG` | RAM by room from a console log (`[ps2] stat` / `ram` / `stack`) |
| `rooms_hash_cmp.py OLD_hm_headless` | state hashes in all rooms (with room changes and loading a checkpoint) against `build/pc/hm_headless` |
