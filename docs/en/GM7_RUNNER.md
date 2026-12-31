# The GM 7.0 runner in `HotlineMiami_Original.exe`: what reverse engineering found

How the engine behaves where OpenGMK (GM8) is silent or differs from GM7. There are only addresses, numbers and algorithms in words here; the runner's code is not copied. All of this is implemented in `src/gm`; the most important differences from OpenGMK are collected in section 13. The mark `[?R3]` is a place that is not fully proven.

## 1. Method

* The file is PE i386, Delphi. Section `CODE`: VMA `0x401000`, file offset `0x400`; `DATA`: VMA `0x585000`, offset `0x183800`. Address = offset − `0x400` + `0x401000`.
* The disassembler is `objdump -d -M intel`; our own tools are in [TOOLS.md](TOOLS.md), section 9.
* **The registration table of built-in functions** (`0x55e6…`–`0x55ea…`): for every function `push <flag>; mov edx, <address of the function>; mov ecx, <number of arguments>; mov eax, <address of the name string>; call <registration>`. The name is a Delphi string (refcount −1, length, text). To search: find the name string → find its address in the code as 4 bytes → the `mov edx` before it gives the function.
* The arguments of a built-in function are an array of records of `0x18` bytes, the real value of argument *k* is the `double` at `[args + 8 + k·0x18]`. `0x402d24` is `Round` (banker's rounding), `0x42c498` is `Floor`.

| GML function | Arguments | Address of the wrapper |
|---|---|---|
| `mp_grid_create` | 6 | `0x55d09c` |
| `mp_grid_add_cell` | 3 | `0x55d19c` |
| `mp_grid_add_instances` | 3 | `0x55d20c` |
| `mp_grid_path` | 7 | `0x55d3a8` |
| `move_bounce_all` | 1 | `0x55c614` |
| `collision_line` | 7 | `0x55d6b0` |

The last two (and `move_bounce_solid`, `0x55c5ec`) are in section 8.

## 2. The `mp_grid` grid

The grid object (the fields are `int`): `+0x04` left, `+0x08` top, `+0x0c` cellwidth, `+0x10` cellheight, `+0x14` hcells, `+0x18` vcells, `+0x1c` the array of cells. The index of a cell is **`x · vcells + y`**. Values: `−1` is occupied, `0` is free, `> 0` is used during the search for a path.
The table of grids: pointers at `[0x5898c8]`, their number at `[0x5898cc]`; with a number that does not exist the function does nothing.

## 3. `mp_grid_add_instances(id, obj, prec)`

The wrapper `0x55d20c`: `obj = Round(arg1)`, `prec = (arg2 >= 0.5)` (the constant `0.5` at `0x55d3a4`).

* `obj = −1` (self) is the current instance; `−2` (other) is other; `−3` (all) is all instances of the room in turn;
* `obj < 100000` is all instances of the object (listed through `0x4b04c4`, the number, and `0x4b04f0`, the n-th; this is the list "object and descendants" that other functions with an object argument use too);
* `obj >= 100000` is the instance with this `id` (linear search, the first match).

For every instance `0x55b630(grid, instance, prec)` is called. Fields of an instance: `+0xc0` bbox_left, `+0xc4` bbox_top, `+0xc8` bbox_right, `+0xcc` bbox_bottom (`int`).

1. `x0 = (bbox_left − left) div cellwidth`, if `x0 < 0` → `0`.
2. `x1 = (bbox_right − left) div cellwidth`, if `x1 >= hcells` → `hcells − 1`.
3. `y0 = (bbox_top − top) div cellheight`, if `y0 < 0` → `0`.
4. `y1 = (bbox_bottom − top) div cellheight`, if `y1 >= vcells` → `vcells − 1`.
5. For `x = x0 … x1`, for `y = y0 … y1` (if `x1 < x0` or `y1 < y0`, nothing):
   * `prec = false` → the cell becomes `= −1`;
   * `prec = true` → if the cell is already `< 0`, skip it; otherwise check the instance against the cell's rectangle `0x4adfa0(instance, x·cw + left, y·ch + top, (x+1)·cw + left − 1, (y+1)·ch + top − 1, precise = true)`; if they overlap, the cell becomes `= −1`.

**`div` is the processor's integer division (`idiv`), that is, it drops the fraction towards zero**, and is not `floor`. The consequence: an instance whose `bbox_right` lies to the left of the grid by less than a cell (`−cellwidth < bbox_right − left < 0`) gives `x1 = 0` and without `prec` marks column 0 (the same at the top). With `prec` the check of the rectangle rejects it.

**The check `0x4adfa0`** (an instance against a rectangle) has the same structure as `check_collision_rectangle` in OpenGMK (`game.rs`): it fails if `bbox_right + 1 <= min(x1, x2)`, `bbox_left > max(x1, x2)`, `bbox_bottom + 1 <= min(y1, y2)`, `bbox_top > max(y1, y2)`; then, if precision is not needed or the instance's mask is not made of pixels (`byte [instance + 0x50] = 0`), there is an overlap; otherwise the mask is checked pixel by pixel (the mask's sprite is `mask_index` if `>= 0`, otherwise `sprite_index`; the frame is `Floor(image_index)`; the coordinates of the rectangle and the position of the instance go through `Round`) by the function `0x4a6a18`. If `byte [instance + 0x110]` is not 0 (the mark of a destroyed instance), the check gives "no overlap" at once.

Use in the game (`scrInitPathFinding` and others): 27 calls, **all with `prec = 1`**; there is one grid, `mp_grid_create(0, 0, room_width/16, room_height/16, 16, 16)`.

## 4. `mp_grid_path(id, path, xstart, ystart, xgoal, ygoal, allowdiag)`

The wrapper `0x55d3a8`: if the path `Round(arg1)` does not exist, it is an error (the string at `0x55d44c`), the result is 0. All four coordinates go through `Round`; `allowdiag = (arg6 >= 0.5)`. The working function is `0x55b7b4`.

**Checks (if any fails → the result is `false`, the path does not change):**
1. `left <= xstart < left + hcells·cellwidth`, `top <= ystart < top + vcells·cellheight`;
2. `sx = (xstart − left) div cellwidth`, `sy = (ystart − top) div cellheight`; the start cell is not occupied (`>= 0`);
3. the same two checks for the goal → `gx`, `gy`.

**The wave (breadth-first search):**
* the start cell `= 1`; the queue is Delphi's `TQueue` (FIFO; the class is confirmed by the VMT `0x42ca90`), it holds cell indices;
* while the queue is not empty: take `cur`; `x = cur div vcells`, `y = cur mod vcells`; if `(x, y) = (gx, gy)`, it is found, leave the loop; `d = cell[cur] + 1`;
* **first** "free" is computed for all eight neighbours (inside the grid and the value of the cell is exactly `0`), by the state before any writes of this step;
* then the neighbours are marked with the value `d` and added to the queue **in this order**:
  1. `(x−1, y)`; 2. `(x+1, y)`; 3. `(x, y−1)`; 4. `(x, y+1)`, each if it is free;
  5. `(x−1, y+1)` if `allowdiag`, it is free **and** `(x, y+1)` and `(x−1, y)` are free;
  6. `(x−1, y−1)` if `allowdiag`, it is free and `(x, y−1)` and `(x−1, y)` are free;
  7. `(x+1, y+1)` if `allowdiag`, it is free and `(x, y+1)` and `(x+1, y)` are free;
  8. `(x+1, y−1)` if `allowdiag`, it is free and `(x, y−1)` and `(x+1, y)` are free.

  So a diagonal step is allowed only when both adjacent orthogonal cells are free (no cutting of corners).

**Building the path (only if it is found):**
1. the path is cleared; `kind = 0` (straight lines), `closed = false` (the precision of the path does not change). **Note:** before this the game calls `path_set_kind(path, 1)` and `path_set_precision(path, 2)`, and `mp_grid_path` resets `kind` to 0;
2. the point `(xgoal, ygoal)` is added, exactly the given (rounded) coordinates, the speed of the point is `100`;
3. from `(gx, gy)` back to the start: `c = cell[x, y]`; a neighbour "fits" if it is inside the grid and its value is exactly `c − 1`. **The first that fits is taken, in the order**: `(x−1, y)`, `(x+1, y)`, `(x, y−1)`, `(x, y+1)`, then (only with `allowdiag`) `(x−1, y+1)`, `(x+1, y+1)`, `(x−1, y−1)`, `(x+1, y−1)`. For a diagonal the only condition here is the value `c − 1` (the adjacent cells are not checked). The order of the diagonals differs from the order in the wave;
4. after a step, if the new cell is not the start, the centre of the cell is added: `(x·cellwidth + left + cellwidth div 2, y·cellheight + top + cellheight div 2)`, speed `100` (`div 2` is an integer division towards zero);
5. at the end the point `(xstart, ystart)` (the given coordinates) is added, speed `100`;
6. the order of the points is reversed (`0x4ab74c`), so the path goes from the start to the goal.

**After the search (found or not):** all cells with a value `> 0` are cleared. The result is `true` / `false`.

Helpers: a point of a path is three `double` (x, y, speed; 24 bytes); `0x4ab1c0(path, x, y, speed)` adds a point at the end; `0x4ab098` clears; `0x4aa9b0` is `kind` (a value outside 0…1 → 0); `0x4aa9cc` is `closed`; `0x4aaf9c` recalculates the path after a change.

## 5. The interpreter

The function of binary operations is `0x52a5…`–`0x52abc9` (the error strings "Wrong type of arguments to …", "Cannot compare arguments.").

| Question | What the GM 7.0 runner does | Consequence |
|---|---|---|
| Comparing real numbers (`<`, `<=`, `=`, `<>`, `>=`, `>`) | computes `a − b` in `double` and compares it with the constant **`0.0`** (`0x52ac24`): **exactly, without a tolerance** | the tolerance 1e-13 of OpenGMK is GM8. The runtime's `double` mode compares exactly, the `float` mode with a tolerance (D-45) |
| Operator precedence | a chain of descent `0x544120` → `0x543fe8` → `0x543eb8` → `0x543d88` → `0x543c58` → `0x543b28` → `0x543a54`: `&& \|\| ^^`; `< <= = == != <> >= >`; `\| & ^`; `<< >>`; `+ -`; `* / div mod`; unary `! - + ~`. Every level is a loop, so associativity is left | as in `parser.py` |
| Comparing a string with a number | the types differ → the error "Cannot compare arguments." | as in the runtime |
| Comparing strings | through the string comparison function (`0x40964c`), the result is an integer, then as for numbers | as in the runtime |
| `&&` (also `||`, `^^`) | both operands are already computed; true means **`>= 0.5`** (the constant `0x52ad44`) | no short circuit, the threshold is 0.5, as in the runtime |
| Reading a variable that is not set | if the flag `byte [0x587b3c]` = 0, it is the error **"Unknown variable …"**, otherwise the value 0 | see below |
| `globalvar` | **an instruction, not a declaration for the whole program.** Token `0x1e` (`0x542009`), executed by `0x52c7c6` → `0x52c6f8` → `0x529974`: when it runs, it sets the name's byte in the table `[0x5baad4]` and creates a global with the value 0 if there was none (`0x4aa43c`). An access without `global.` checks the byte (`0x52bb53` → `0x5299fc`) | before it runs the name is an instance variable, after that a global one. The bytes are part of `game_save` (`0x529a48`) and `game_load` (`0x529aa4`); `game_restart` does not reset them. OpenGMK does the same (`Instruction::GlobalVar`). Runtime: `gm_globalvar` (`runtime.c`) |

In HM this concerns `check` (`scrGoGetWeapon`, `scrHoboGetWeapon`, `scrPoliceGetWeapon`) and `myx` / `myy` (`scrInstanceNearest`). The consequence in the exe itself: once any enemy has gone for a weapon in a session, the `check` of the puzzle letters becomes shared, and only the last letter in order falls into its cell; the Updated port does not have this ([UPDATED_PORT.md](UPDATED_PORT.md)).

**The flag `0x587b3c` is `treat_uninitialized_as_0`.** The loader of the settings of version 702 (`0x4a9c90`) reads the fields in the same order as `tools/gm7dec/exe.py`. In the game the flag = 0, and a variable that is not set is an error.

**"Frame 0".** After loading a room the engine draws it even before the first Step (OpenGMK `game.rs load_room`: after Room Start, unless another room change was requested). `objTitle` relies on this: its Step reads `color`, which only Draw sets. Without this drawing the menu would give an error. The conclusion rests on OpenGMK and on the fact that the original shows no error.

## 6. What is not taken apart yet

* the pixel check of a mask against a rectangle `0x4a6a18` (section 3);
* the `advanced` mode of bouncing (`0x4d82f8`…), not used in HM; a mask outside the sprite's bbox in `0x4a6f80` (section 8);
* building a curved path (`kind = 1`, `0x4aacf4`), unreachable in HM (section 7.2); the runtime reports an error instead of inventing something;
* other differences from OpenGMK are in section 13. An independent check of everything together is the reference engine `tools/gmlc/refgm.py` ([TOOLS.md](TOOLS.md), section 2).

## 7. Paths and moving along a path

The implementation is `src/gm/path_core.c` (the model, the step, the grid), `src/gm/paths.c` (built-in functions, the instance), the movement loop and collisions are in `src/gm/runtime.c`. Tests: `tools/gmlc/tests/test_paths.py`, `test_runtime_smoke.py` (`test_paths_selftest`, `test_enemy_follows_grid_path`).

### 7.1. The table of paths and the wrappers

| GML function | Arguments | Wrapper | What it does |
|---|---|---|---|
| `path_add` | 0 | `0x56f7fc` → `0x4abeec` | the counter `[0x587b4c]` += 1, the arrays grow, **the counter − 1** is returned |
| `path_exists` | 1 | `0x56f314` → `0x4abde4` | `0 <= id < counter` and the slot is not empty |
| `path_get_length` | 1 | `0x56f3ac` | the length, **−1** if it does not exist |
| `path_set_kind` | 2 | `0x56f740` → `0x4aa9b0` | `Round`; outside 0…1 → 0; recalculation |
| `path_set_closed` | 2 | `0x56f77c` → `0x4aa9cc` | `>= 0.5`; recalculation |
| `path_set_precision` | 2 | `0x56f7c0` → `0x4aa9d8` | `Round`, limited to 0…8; recalculation |
| `path_start` | 4 | `0x55cbb0` → `0x4ad8ec` | see 7.3 |
| `path_end` | 0 | `0x55cc00` → `0x4ad8ec` | the same function with the path −1 |
| `mp_grid_create` | 6 | `0x55d09c` → `0x55c010` | all arguments go through `Round`; the number is **the first empty slot** of the table `[0x5898c8]`, otherwise a new one at the end |

* The loader of path resources (`0x4abcbc`, version 420) writes **the number of slots** into the counter. HM has 1 empty slot, so **the first `path_add` gives 1** (as in OpenGMK: `paths.len()`). This matters: the game checks `path_index>0` (26 places).
* The constructor of a path (`0x4aafc0`): `kind = 0`, **`closed = 1`**, `precision = 4`, no points. In OpenGMK `path_add` gives `closed = false`, which is a difference; after `path_add` the game mostly calls `path_set_closed(path,false)` itself, and `mp_grid_path` resets `closed` too.
* Fields of an instance: `+0x114` path_index (`int`), `+0x118` path_position, `+0x120` path_positionprevious, `+0x128` path_speed, `+0x130` path_scale, `+0x138` path_orientation (`double`), `+0x140` path_endaction (`int`), `+0x148` / `+0x150` the anchor point (path_xstart / path_ystart, not available in GML). The setter of `path_position` (`0x4acb90`) limits it to 0…1.

### 7.2. The model of a path

* A point is `x, y, speed` (`double`); a control node is a point + the accumulated distance (32 bytes). A path: `+0x4` points, `+0x8` their number, `+0xc` kind, `+0x10` closed, `+0x14` precision, `+0x18` nodes, `+0x1c` their number, `+0x20` length.
* Recalculation (`0x4aaf9c`): `kind = 1` → a curve (`0x4aacf4`, not taken apart), otherwise `0x4aaae0`: a node for every point, if `closed` also the first point; then `0x4aa9f4`: the distance of the first node is 0, of each next one the previous + `√(dx² + dy²)`; the length is the last one.
* A curve is unreachable in HM: the game calls `path_set_kind(…,1)` only in Create right after `path_add` (the path is empty), and `mp_grid_path`, which adds the points, resets `kind` to 0.
* The point at a position (`0x4ab330`): without nodes `(0, 0, 100)`; one node or length 0 gives the first node; the position is limited to 0…1; 0 → the first node, 1 → the last one; otherwise `d = length · pos`, the segment `i` is the first (from 0, not beyond `n − 2`) for which `d < dist[i+1]`; the result is `x0 + (x1 − x0)·(d − dist[i]) / (dist[i+1] − dist[i])` (the same for `y`, `speed`); a segment of zero length gives the node `i`.

### 7.3. `path_start` / `path_end` (`0x4ad8ec`)

Arguments: instance, path, the flag "relative" (`absolute < 0.5`), endaction, orientation, scale, speed. `path_start` passes orientation 0, scale 1; `path_end` passes the path −1.

1. `path_index = path`; if the path < 0, **nothing else** (so `path_end` does not change the position, speed and so on);
2. there is no path or its length is not > 0 → `path_index = −1`, leave;
3. `path_speed = speed`; the position = 1 if `speed < 0`, otherwise 0; `positionprevious` = the position;
4. `path_scale = scale`; if `scale < 0` → `path_index = −1`, leave;
5. orientation, endaction;
6. absolute mode: the instance is moved to the point of the path at position 0 (at 1 if `speed < 0`) by `0x4ad740` (`x, y` are written only if they change);
7. the anchor = the current `x, y`.

The consequence for the game: `mp_grid_path` puts `(Round(x), Round(y))` as the first point, so an absolute `path_start` moves the enemy to whole coordinates every time the path is rebuilt (visible in a trace: a step of up to 2.6 px on the frame of rebuilding).

### 7.4. The step along a path (`0x4ada80`) and the movement loop

**The step** (returns "end of the path"):
1. there is no path (`path_index < 0` or it does not exist), its length is not > 0, or `path_speed = 0`: nothing;
2. `a = π · orientation / 180`; `t = speed of the point at the current position / (100 · scale)`; **position = path_speed · t / length + position** (written into the field at once);
3. if the position is `>= 1` or `<= 0`, it is the end: endaction 1 is `±1` to the position (`+1` if `< 0`); 2 is `pos ∓ 1` and moving the anchor by `(end − start)`, rotated and multiplied by scale (`−` if `pos < 0`); 3 is, for `pos < 0`, `pos = −pos`, `speed = |speed|`, otherwise `pos = 2 − pos`, `speed = −|speed|`; anything else (0, negative, > 3) is `pos = 1`, `path_index = −1`;
4. the new point (even after stopping): `(x, y) = point(pos) − point(0)`; `x' = (cos a · x + sin a · y) · scale + anchor_x`, `y' = (cos a · y − sin a · x) · scale + anchor_y`. **In OpenGMK the sign of `sin` is the opposite** (`x·cos − y·sin`); in HM `path_orientation` is always 0, so the game is not affected;
5. writing: **`hspeed = x' − x`** (`0x4acae4`), **`vspeed = y' − y`** (`0x4acb14`): both setters act only when the value changes and recalculate speed / direction (`0x4ac618`); then **`speed = 0`** (`0x4acab4`, only when it changes; recalculates hspeed / vspeed); then `x, y = x', y'`. So `direction` comes from the vector of the step with "fudge" rounding, and does not change if the step is zero. In OpenGMK: `set_direction(atan2)` (0 for a zero step) and `set_speed(0)`.

**The movement loop of a frame** (`0x54084d`) is **one pass over the instances**: friction and gravity (`0x4ad7ec`), the step along the path, at the end of the path **at once the event Other 8** (End of Path), then `x += hspeed, y += vspeed` (`0x4ad740`). In OpenGMK (GM8) friction and gravity come first for all, then for each `x += hspeed` and **after it** the step along the path. The runtime follows GM7; without paths the order is neutral.

**Collisions with solids** (`0x53c313`…`0x53c469`): both go back in `x, y` and **path_position** (a setter with limits); the events; then **the step along the path for both** (the end event is not called here) and `x += hspeed` for both; if they still overlap, they go back again with path_position.

HM has no End of Path events (the types of Other events in the game: 0, 2, 3, 4, 5, 7).

### 7.5. Other differences between GM7 and OpenGMK (see section 13.4)

* `0x4ac618` (speed / direction from hspeed / vspeed): "fudge" rounding (threshold 0.0001) is applied to **speed** too, not only to direction as in OpenGMK's `update_speed_direction`. Also: `hspeed = 0` → direction is exactly 270 / 90 / 0 without `atan2`.
* The setter of `speed` (`0x4acab4`) does nothing if the value has not changed (OpenGMK's `set_speed` always recalculates).
* Friction (`0x4ad7ec`): `new = speed > 0 ? speed − f : speed + f`; if the sign has changed (through 0), `speed = 0`, otherwise, if `speed ≠ 0`, `speed = new`. For positive friction this equals OpenGMK; for negative it does not.

## 8. Bouncing and `collision_line`

The implementation is `src/gm/builtins.c` (`move_bounce_*`, `collision_line`), `src/gm/runtime.c` (`gm_check_collision_line`). Tests: `test_runtime_smoke.py` (`test_collision_line_matches_runner_reference`, `test_move_bounce_matches_runner_reference`).

| GML function | Arguments | Wrapper | Core |
|---|---|---|---|
| `move_bounce_solid` | 1 | `0x55c5ec` | `0x4d8288(instance, advanced = arg >= 0.5, all = 0)` |
| `move_bounce_all` | 1 | `0x55c614` | `0x4d8288(…, all = 1)` |
| `collision_line` | 7 | `0x55d6b0` | `0x4d72d8` → `0x4ae540` → `0x4a6f80` |

### 8.1. Bouncing (`0x4d8288`, the normal mode is `0x4d84a7`)

"Occupied at (x, y)" is `0x4d8258`: for `_all` it is `place_empty` (`0x4d7cb8`: move the instance temporarily, check the collision with every instance of the list, move it back), for `_solid` it is `place_free` (`0x4d7d48`: the same only with solids, the byte `[+0xd1]`).

1. if the current position is occupied, `x, y = xprevious, yprevious`;
2. `xb` = occupied(x + hspeed, y), `yb` = occupied(x, y + vspeed), `d` = occupied(x + hspeed, y + vspeed); all three are computed;
3. `xb` and `yb` → `hspeed = −hspeed`, `vspeed = −vspeed`; otherwise, if neither `xb` nor `yb` but `d` → both; otherwise `xb` → only `hspeed`, `yb` → only `vspeed`. The setters are `0x4acae4` / `0x4acb14` (only when changed, recalculating speed / direction, section 7.4).

The result equals OpenGMK's `bounce`. The `advanced` mode (trying angles in steps of 10°, `0x4d82f8`…) is not used in HM (all 12 calls have the argument 0) and is not implemented.

### 8.2. `collision_line(x1, y1, x2, y2, obj, prec, notme)`

The wrapper: `obj = Round(arg4)`, `prec = arg5 >= 0.5`, `notme = arg6 >= 0.5`; the result is the `id` of the first instance found or −4. The search (`0x4d72d8`): `obj = −3` is all instances of the list; `obj < 100000` is an object with its descendants (`0x4b04c4` / `0x4b04f0`; nobody for −1 / −2); otherwise the instance with this `id`; the instance itself (with `notme`) and instances with `[+0x110] ≠ 0` are skipped.

**An instance against a line** (`0x4ae540`), all in real numbers:
1. it fails if `bbox_right + 1 <= min(x1, x2)`, `bbox_left > max(x1, x2)`, `bbox_bottom + 1 <= min(y1, y2)`, `bbox_top > max(y1, y2)` or `[+0x110] ≠ 0`;
2. order the ends by x; if `bbox_left > x1`, then `y1 = (bbox_left − x1)·(y2 − y1)/(x2 − x1) + y1`, `x1 = bbox_left`; if `bbox_right + 1 < x2`, then `y2 = (bbox_right + 1 − x2)·(y2 − y1)/(x2 − x1) + y2`, `x2 = bbox_right + 1`;
3. it fails if `bbox_top > y1` and `bbox_top > y2`, or `y1 >= bbox_bottom + 1` and `y2 >= bbox_bottom + 1`;
4. without precision or when the instance's mask is not made of pixels (`[+0x50] = 0`), it is a hit; without a sprite (`mask_index`, otherwise `sprite_index`) or frames it is a miss;
5. precisely: `0x4a6f80(sprite, frame = Floor(image_index), bbox, Round(x1), Round(y1), Round(x2), Round(y2), image_xscale, image_yscale, image_angle, Round(x), Round(y))`.

**`0x4a6f80`:** an imprecise sprite (`[sprite + 0x34] = 0`) is a hit; the frame is taken modulo the number of frames. If `x1 = x2` or `y1 = y2`, it is the rectangle `(min, min, max, max)` through `0x4a6a18` (as "an instance against a rectangle", section 3). Otherwise `s = sin(−a)`, `c = cos(−a)`, and it walks along the longer axis (`|x2 − x1| >= |y2 − y1|` means along x):
* the ends are ordered by this axis; `slope = (y2 − y1)/(x2 − x1)` (the other way round when walking along y);
* `px` goes from `max(x1, bbox_left)` to `min(x2, bbox_right)` of the instance (not `bbox_right + 1`); `ly = (px − x1)·slope + y1`, **without rounding**;
* the pixel of the mask: `mx = Floor(((px − ix)·c + (ly − iy)·s)/xscale + xorig)`, `my = Floor(((ly − iy)·c − (px − ix)·s)/yscale + yorig)`, the same formula as in the runtime's `mask_point`; the mask is an array `[frame][x][y]` of the full width / height of the sprite, the check is `0 <= mx < width`, `0 <= my < height`.

Differences from OpenGMK's `check_collision_line`: the range of points is limited by the bbox of the instance (OpenGMK goes through the whole clipped line from the rounded ends, including `bbox_right + 1`), a vertical / horizontal line is a rectangle. The runtime reads the mask inside the sprite's bbox (`[?R3]`: this is equivalent if there are no mask pixels outside the bbox, which is so for an automatic bbox).

In HM: `collision_line(objPlayer.x, objPlayer.y, targetx, targety, objSolid, 1, 1)` in `scrHearPlayer` (the condition of a `while`: look for a point that the enemy "hears" without a wall between it and the player).

## 9. Persistent rooms, `game_save` / `game_load`

The implementation is `src/gm/runtime.c` (the part on the state of rooms and saving, `load_room`, `do_game_load`), `builtins.c` (`game_save`, `game_load`, `room_set_persistent`). Tests: `test_runtime_smoke.py` (`test_persistent_room_keeps_state`, `test_game_save_load_restores_state`, `test_death_restart_uses_game_load`).

| GML function | Wrapper | What it does |
|---|---|---|
| `game_save` | `0x55e518` → `0x4d8ec0` | writes at once |
| `game_load` | `0x55e4f4` | the file name → `[0x58a17c]`, the scene change code `[0x58a1c4] = −300`: **postponed to the end of the frame**, like a room change (the same variable, so the other phases of the frame are skipped) |
| `room_set_persistent` | `0x5709d0` | the flag of the room resource |

**The format of GM 7.0 `game_save`** (`0x4d8ec0`): the magic number `0x21c`; integers: game_id `[0x5899f4]`, the room `[0x58a014]`, `transition_kind` `[0x58a04c]` (passed by `room_goto`), score `[0x589dec]`, lives `[0x589b44]`; `double` health `[0x589bd4]`; the integers of the cursor `[0x589aac]`, `[0x58a068]`; the boolean `auto_draw` `[0x589c3c]`; the global variables (`0x529a48`); **an array of all rooms** `[0x589ed0]`: for every slot "present / absent" and the state of the room (`0x4b0024`), that is, with the saved state of persistent rooms; at the end two integers (the last ids of an instance and a tile). The order equals OpenGMK's `GMSave`, but OpenGMK writes only the current room (its code says "TODO persistent stuff"). **The random number generator** (`random_set_seed` writes `[0x58a16c]`), data structures, paths and surfaces are **not** in the snapshot.

**The runtime:** the snapshot is in a VFS in memory (it is not written to the Memory Card; the game uses `tempsave.sav` only through `game_save` / `game_load`): global variables and arrays, the persistent flags of rooms, saved rooms, the current room (with persistent instances), `last_instance_id`. The runtime has no score / lives / health / cursor / `transition_kind` (the game does not use them). Loading (OpenGMK `load_gm_save`): without events, all instances are replaced, the input is cleared.

**A persistent room** (OpenGMK `load_room`): on leaving, if the room is persistent, its state (size, speed, views, backgrounds, colour, tile flags, instances except the persistent ones) is saved; on returning it is restored without creating instances, Create and the room code, while Room Start runs; a persistent instance replaces a saved one with the same id. The saved state is compact: an instance sets on average 1–3 own variables of 475, so all 47 persistent rooms together take ≈ 2.3 MB (stored densely it would be 26 MB on the PS2).

**In the game:** the mechanism that discards saved rooms (`global.resetstory`, `scrResetStory`, `objSurfacer`) is switched off: the assignments `global.resetstory=1` in `objPlayerCarEnter` are commented out; at the end of a level the game goes to the next chapter without `game_restart`. So in the original saved floors accumulate until `game_restart`. Restarting a level: on entry `objMaskMenu` / the effectors call `game_save(tempsave.sav)` (with `global.loaded=1` while saving), after a death `objEffector` calls `game_load`; in the Step after loading the branch `global.loaded=1` bakes the floor again (`scrSurfaceTiles`).

**Surfaces between rooms (D-65):** on Room End of a persistent room `objSurfacer` copies `surf3` into a sprite (`scrSaveSurface` → `sprite_create_from_surface`) and puts it into the instance `objSurfaceReturn`, which is saved with the room; on returning, after baking the floor, it clears `surf3` and draws the sprite, then calls `sprite_delete`.

**`sprite_create_from_surface(id, x, y, w, h, precise, transparent, smooth, preload, xorig, yorig)`** has 11 arguments in GM 7.0, the wrapper is `0x56d958`: the number is a new slot at the end (`0x4a8988`); the area goes through `Round`; `0x4a2f28` copies the area of the surface into a 32-bit bitmap; `0x4a77bc` creates the frame (fields of the sprite: `+0x2c` precise, `+0x3c` transparent, `+0x3d` smooth, `+0x3e` preload, `+0x24/+0x28` xorig / yorig) through `0x48c5f8`: a copy of the pixels with alpha, then, if `transparent`, **a colour key** `0x48c70c`: the RGB of the pixel `(0, h−1)` (bottom left), and every pixel with exactly this RGB gets alpha 0; if also `smooth`, smoothing `0x48c768` (in HM smooth = 0). The call in HM is `(surf3, 0, 0, w, h, 0, 1, 0, 1, 0, 0)`.

## 10. `screen_refresh` and `sleep`

The addresses: `python3 -I tools/gm7dec/find_builtin.py raw_dump/HotlineMiami_Original.exe screen_refresh sleep screen_redraw`.

| GML function | Wrapper | Core |
|---|---|---|
| `screen_refresh` | `0x554a28` | `0x4a4390` |
| `screen_redraw` | `0x554a10` | `0x4c0b10` (drawing, not taken apart), `0x4a42d4` (showing), `0x4a42b4` (`BeginScene`) |
| `screen_wait_vsync` | `0x554a34` | `0x49e458` |
| `sleep` | `0x55e590` | `0x49c650` |

**`screen_refresh` (`0x4a4390`).** If there is no D3D8 device (`[0x587a64] = 0`), it returns. Otherwise: the rectangles of the source (0, 0, the width and height of the back buffer `[0x587a68]`, `[0x587a6c]`) and of the destination (an area of the window, `0x49d47c`); if the synchronisation flag `[0x587a7c]` is set, `screen_wait_vsync`; then `IDirect3DDevice8::Present` (`call [vtbl + 0x3c]`, index 15). There are no Draw events. Showing at the end of a frame is `0x4a42d4` (called from the frame loop `0x540bcd`, `0x540c99` and from `screen_redraw`): `EndScene` (`vtbl + 0x8c`), the same rectangles, vsync by the same flag, the same `Present`, on an error the lost device is restored (`0x4a3e20`); a new frame begins with `0x4a42b4` → `BeginScene` (`vtbl + 0x88`). `screen_refresh` does the same `Present` without `EndScene` / `BeginScene`. So `screen_refresh` = "show the back buffer as at the end of a frame".

**The back buffer after showing.** The device is created in `0x4a39a8` (`IDirect3D8::CreateDevice`, `call [vtbl + 0x3c]` on `[0x587a60]`): `D3DPRESENT_PARAMETERS` at `[ebp − 0x48]`, `BackBufferCount = 1`, `Windowed = TRUE`, **`SwapEffect = 3` (D3DSWAPEFFECT_COPY)**; only if creating fails it tries again with `SwapEffect = 1` (DISCARD). `PresentationInterval = 0`. With COPY the contents of the back buffer do not change after `Present`, and the game's code can go on drawing over them (in HM: `scrShowDate`, `objDateRewind` clear the screen once before the loop).

**The synchronisation flag `[0x587a7c]`** is written by the creation of the device (an argument, `0x4a39d0`) and by the setter `0x4a3474` (`set_synchronization`). HM does not call `set_synchronization`, and in the settings `use_vsync = 0` (the layout of the v702 settings is checked in section 5). `[?R3]` That the argument of creating the device is really `use_vsync` was not traced through the call.

**`sleep(ms)` (`0x55e590`).** `ms · 1000.0f` (the constant `0x55e5b0` = 1000.0) → `fistp` into a 64-bit integer (FPU rounding to the nearest even) → `0x49c650(µs)`:
* µs ≤ 0: return;
* the time is `0x49c5c4`: `QueryPerformanceCounter` relative to the start value `[0x58bf04]`, divided by the frequency and multiplied by 1,000,000.0 (`0x49c64c`), without the counter `timeGetTime · 1000`;
* from 2000 µs on: `WaitForSingleObject([0x58bf00], (µs − 1000) / 1000)` (an event that nobody signals, so a sleep of that many ms);
* then a loop of `Application.ProcessMessages` (`0x47b890`) until the end by the timer (it also leaves if the timer wraps around).

Processing window messages during `sleep` updates GM's keyboard state; the runtime reads the platform's input once per frame and does not model this (in HM `sleep` is only in the loops that show the date and before `game_end`).

**The runtime.** `draw.c: screen_refresh` → `gm_present_hook` (the platform shows the buffer as at the end of a frame and keeps the contents); inside the Draw of an automatic frame (`objDizzy`, depth −100000, drawn last) showing is postponed to the end of the frame (`gm_state.refresh_pending`; the frame is then shown even if the room changes). `builtins.c: sleep` → `gm_sleep_hook`.

## 11. The seed of the generator at the start of the game

`random_set_seed` (`0x5521a4`) and `random_get_seed` (`0x5521c0`) work through the pointer `[0x58a16c]` = `0x585008`, which is Delphi's `System.RandSeed`; the generator is `RandSeed · 0x08088405 + 1` (`0x4033a7`). Only `random_set_seed` and `System.Randomize` (`0x402c7c`) write `RandSeed`: the lower 32 bits of `QueryPerformanceCounter` (`0x4013b4`), without it `GetTickCount` (`0x4013bc`).

`Randomize` is called by GML `randomize()` (`0x5521df`; not used in HM), **the start of the game `0x5405dc`** (`0x540618`: after clearing score `[0x589dec]`, lives `[0x589b44]` = −1, the cursor `[0x589aac]` / `[0x58a068]` and `transition_kind` `[0x58a04c]`, before loading the first room), and also by `0x518e61` and `0x485eef` (not taken apart). So in the original the seed at the start is different every time: an enemy's weapon `round(random(6))`, the spread of blood and so on differ from start to start.

**The runtime:** `gm_init_seed` (`runtime.c: gm_init`). `hm_sdl` takes the seed from `SDL_GetPerformanceCounter`, the PS2 from COP0 Count. The tools (`hm_headless`, `hm_gssim`, PS2 `DEBUG=1` with start keys) leave 0 so that runs can be repeated; `--seed N` sets the seed explicitly, and `--record` writes it in the line `S`. `game_restart` in the runner: the wrapper `0x55e4e8` (registration table `0x55ec13`, 0 arguments) only writes the code −200 into the variable of the next room `[[0x58a1c4]]` (`0x4d8bd4`; `game_end` is −100, `0x4d8bc8`). On −200 the main loop (`0x5409ec`, `0x540bde`, `0x540caa`) calls `0x540698` (the end of the game), then **`0x5405dc` (the start of the game), that is, `Randomize` too**: in the original the seed is new after `game_restart`. **The runtime does the same:** `do_game_restart` takes a new seed from the platform's `gm_restart_seed_fn` (PS2: COP0 Count, `hm_sdl`: the performance counter; tools with keys: the same fixed seed). In input recordings (from `HMREC 3`) every restart is a line `R <frame> <seed>`; recordings of versions 1–2 are replayed without reseeding (`gm_reseed_on_restart = 0`).

**Resources on `game_restart`** (the same analysis, following the calls of `0x540698` + `0x5405dc` for 4 levels, each function disassembled from its own address): the restart branch does **not touch** the tables `ds_list` `[0x589910]`, `ds_map` `[0x589914]`, `ds_grid` `[0x58991c]` and `mp_grid` `[0x5898c8]`/`[0x5898cc]` (the addresses come from `ds_list_create` `0x57a4b8`, `ds_map_create` `0x57adf8`, `ds_grid_create` `0x57c08c`, `mp_grid_create` `0x55d09c`): in GM 7.0 they survive `game_restart`, as in the runtime. Surfaces and text files share only service functions with the restart (`0x4a4758`, `0x4a28e4`): freeing them is neither proven nor disproven (indirect calls were not traced).

## 12. Sound

The runner plays effects through **DirectMusic** (not DirectSound directly), the game plays music through `bgm.dll`, a wrapper of BASS 2.3. The addresses are the runner's; the behaviour of DirectMusic itself was measured on Windows 11 with programs that make the same calls: `tools/audio/win/dmusic_timing.cs`, `dmusic_capture.cs`.

**Initialisation `0x4896d8`:** `IDirectMusicPerformance8::InitAudio(…, DMUS_APATH_DYNAMIC_STEREO = 8, 64 channels, DMUS_AUDIOF_ALL = 0x3F, pParams = NULL)`. The default parameters mean a synthesizer at **22,050 Hz** ([documentation](https://documentation.help/DirectMusic/dmusaudioparams.htm)); the measured buffer is 22050 Hz, 2 channels, 16 bits.

**Loading `0x489b88`:** a segment from memory (`IDirectMusicLoader8::GetObject`), `Download`, a separate audio path for every sound (`CreateStandardAudioPath(8, 64, TRUE)`, `0x4895d0`). Then effects (`0x48a32c`), volume (`0x48a208`), pan (`0x48a268`; 0 everywhere in HM).

| Function | Address | Action |
|---|---|---|
| `sound_play` / `sound_loop` | `0x57ee54` / `0x57eeb0` → `0x489ebc` | `SetRepeats(0 / −1)`, `PlaySegmentEx`; kind 1 has the flag `0x4000` (primary segment), the others (in HM all are kind 0) **`0x80` (secondary): a new voice over the previous ones** |
| `sound_stop` | `0x57ef0c` → `0x48a0d8` | `StopEx(segment, 0, 0)`, all its voices |
| `sound_isplaying` | `0x57ef74` → `0x48a16c` | `IsPlaying(segment) = S_OK` |
| `sound_exists`, `sound_get_name`, `sound_replace` | `0x56ea64`, `0x56ea9c`, `0x56ec20` | a name that does not exist is `<undefined>` |

A sound that does not exist is the runtime error "Sound does not exist." (not fatal). Only `sound_stop_all` stops all sounds (HM does not have it): changing the room and `game_restart` do not stop sounds.

**Volume:** `Round(volume · 9600) − 9600` hundredths of a decibel, which is not linear: 0.96 → −3.84 dB, 0.87 → −12.48 dB, 0.76 → −23.04 dB. Measured: −1248 gives −12.42 dB.

**The output of the synthesizer (measured with tones of 1, 8 and 15 kHz, `sndHit`, `sndGlass1`):** mono → **−7.10 dB** (0.4414) on each channel, stereo → **−4.10 dB** (0.6235). A 44,100 Hz file plays **every second sample without a filter**: 15 kHz is heard as 7.05 kHz without attenuation. This model reproduces `sndHit` with an error of ≤ 2 units of the lowest bit.

**The timing of `sound_isplaying` (measured, 12 starts):** after `sound_play` it says "no" for another 92–115 ms (median 110.7), then "yes" for exactly the length of the file; after `sound_stop` it says "yes" for another ≈ 110 ms. So right after a start the function says "not playing", and several panes broken within these ≈ 7 frames are each heard. `choose(sndGlass1, sndGlass2)` depends on this, and with it the random number generator. `[?R7]` The delay is a property of the sound system of the player's PC.

**Effects (`SetFX` on the path's buffer, default parameters):** bit 1 is chorus (`sndGlass2`), bit 4 is flanger (`sndCarEngine`); measured: `S_OK`, the effect works. The formula derived from the response of the DMO to impulses (22,050 Hz): `out = 0.5 · x[n − z] + 0.5 · line(n − D(n))`, `line[n] = x[n] + fb · line[n − (⌊d⌋ + 2)]`, `D(n) = d + 2 + d · depth / 2 · sin(2π f n / 22050 + φ)`, linear interpolation.

| Effect | `d`, samples | depth | fb | f, Hz | φ of the right | z |
|---|---|---|---|---|---|---|
| chorus | 352.8 (16 ms) | 0.10 | 0.25 | 1.1 | 90° | 0 |
| flanger | 44.1 (2 ms) | 1.00 | −0.50 | 0.25 | 0° | 2 |

Against the DMOs themselves: flanger (`sndCarEngine`) ≤ 2 units of the lowest bit, chorus (`sndGlass2`) a root mean square of 2.7 with a signal level of 2311.

**`bgm.dll`** (33 KB, exports `bgm_*`): `bgm_Init` without arguments → `BASS_Init(−1, 44100)`; `LoadStream` → `BASS_StreamCreateFile`, **a new stream every time**, even for the same file; `Play` → the loop flag + `BASS_ChannelPlay(…, restart = 1)`; `Stop` → `BASS_ChannelStop`; `SetAttr "cVolume"` → `atoi` of the string, 0…100, `BASS_ChannelSetAttributes`; the scale is linear, the default in BASS ([documentation](https://www.un4seen.com/doc/bass/BASS_CONFIG_CURVE_VOL.html)), and through `BASS_SetConfig` `bgm.dll` changes only the global volumes (parameters 4, 5, 6); `Close` → `BASS_Free`. The name of the attribute is not case-sensitive. The Steam folder does not have `Bridal` and `Lemuria`, to which the GML refers.

**Here:** `src/gm/sound.c`, `src/gm/external.c`, the preparation is `tools/audio/hm_audio.c`. The levels, effects and overlapping voices of this section apply only with `pack_audio.py --sound exe`: the default is the model of Updated (D-88, [UPDATED_PORT.md](UPDATED_PORT.md), "The sound of effects").

## 13. Instance lists, collisions, "fudge" and built-in functions

Here are the places where the GM 7.0 runner behaves differently from OpenGMK (GM8). The runtime follows the runner; input recordings before version 19 are replayed with the former semantics, those of OpenGMK (`GM_RUN7` in `rt.h`). Tests: `test_run7.py`, `test_hsv.py`.

### 13.1. One main list

A room (`[0x5af2f4]`) has: the main list `+0x6c` (number `+0x68`), inactive ones `+0x74` (`+0x70`), the lists "exactly this object" `+0x78` (`+0x7c`) and "object with descendants" `+0x80` (`+0x84`).

| What | Address | Rule |
|---|---|---|
| a new instance | `0x4b0394` | to the end of the main list and to the end of the lists of its object and its ancestors |
| drawing | `0x4b0534` | **sorts the main list in place** by depth (larger first), a stable insertion sort |
| clean-up after End Step and before Room End | `0x4b05c0` | throw out the destroyed; **if there was at least one, rebuild the lists by object from the main one** |
| (de)activation | `0x4b061c` | at once: inactive ones go into a separate list, activated ones **to the end** of the main one; the lists are rebuilt |
| Step, Alarm, Collision and others | `0x53cf74`, `0x53ce80` | objects by index, for each the list "exactly this object", the number is fixed at the start |
| Room Start / End, Game Start / End | `0x4b37d4` | the main list |
| `with`, `instance_*`, `collision_*`, `place_meeting` | `0x4b04f0` | the list "object with descendants" |

The consequence: after the first destroyed instance `with objEnemy`, `with objWeapon` and the search by parent go **by depth**, not by the order of creation. Within one object the order is what it was (the depths are equal).

### 13.2. Loading a room (`0x540448` → `0x540048`)

1. clean-up; Room End (Game End on a restart); persistent instances are copied, the originals are marked as destroyed; a room that is not persistent is freed;
2. the new room: all its instances are created at once, without events. If the room is saved, it is taken as it is;
3. persistent instances **are added to the end** of the main list (an instance of the room with the same id is marked as destroyed);
4. only for a new room: for each own instance **first the creation code, then Create**;
5. Game Start (at the start of the game); the room code with a dummy instance (object 0, id 0) that is not in the lists; Room Start;
6. if no room change was requested, drawing ("frame 0", section 5).

In the game this is visible after stairs: the player is the last among the instances of the same depth, that is, drawn on top of them.

### 13.3. Collisions

* **Pairs (`0x53bf80`):** for every object A and every B in ascending order of index there is a pair (A, B) if A has a collision event with B or its ancestor (`0x4b18c0`). Pairs have a direction; when both have the event, there are two pairs, and each event runs twice (the game has 0 such pairs of 1313).
* **The phase (`0x53c22c`):** pair by pair; in a pair all A × all B. If at least one is solid, both go back to `xprevious`, `yprevious`; the event of A, then of B (even if A has just destroyed it); solid: the step along the path and `x += hspeed` for both, and if they overlap again, back.
* OpenGMK groups the pairs by the smaller index. The difference in the game: in one frame a bullet (8) touches the wall `objWallBrickV` (64) and the enemy `objEnemyPatrol` (28). The runner handles all walls of the bullet first, so the enemy is unharmed.
* **Masks (`0x4ae7c4` → `0x4a6368`):** if both are imprecise, an overlap of the bboxes is enough, **rotation is not seen**; if at least one is precise, pixel by pixel, and an imprecise sprite is then the whole frame `width × height`, not its bbox. Every frame has its own mask, a pixel is `alpha ≠ 0` (`0x4a61a4`).
* **A destroyed instance touches nobody** (`0x4ae7f0`): the mark `+0x110` is checked for both. The code of the event goes on after `instance_destroy()`, and there `place_meeting` gives 0, `place_free` gives 1. In the game this is, for example, the first frame of a finishing move (`objPlayerMouse` Step).
* **bbox (`0x4ac250`):** angle 0: left `Round((left − xorig) · xscale + x)`, right `Round((right − xorig + 1) · xscale + x − 1)`, swapped if necessary; otherwise `l`, `r − 1`, `t`, `b − 1` are rotated, and left `= Round(min(c·r, c·l) + x + min(s·b, s·t))`, top `= Round(min(c·b, c·t) + y − max(s·r, s·l))` and so on. OpenGMK computes the same in another order, and at an exact half the neighbouring pixel comes out.
* `move_contact_*` (`0x4d809c`), `move_outside_*` (`0x4d8180`), `place_free` (`0x4d7d48`) are as in the runtime.

### 13.4. Movement and "fudge"

The runner turns a number closer than **0.0001** to an integer into that integer in: `lengthdir_x` / `_y` (`0x5536a8`, `0x553734`), `hspeed` / `vspeed` from an angle (`0x4ac800`), `direction` and `speed` from `hspeed` / `vspeed` (`0x4ac618`). In `float` this matters more than in `double`: without it `lengthdir_x(8, 90)` gives −3.5e−7.

* `hspeed = 0` (and −0): the angle is exactly 270 / 90 / 0, without `atan2`; the same in `point_direction` (`0x5535f1`) when `x1 = x2`.
* The setters `speed`, `direction`, `hspeed`, `vspeed` do nothing with the same value. `motion_add` and gravity (`0x4ad780`) always recalculate.

### 13.5. Computing

* **Precision:** the D3D8 device is created with the flags `0x22`, `FPU_PRESERVE | SOFTWARE_VERTEXPROCESSING` (`0x4a3adb`), the FPU control word is `0x1332`: expressions are computed in 80 bits, stored in `double`. So D-45 ("the original uses `double`") is right.
* `div` is the quotient in `double`, then **towards zero** (`0x52a68a`; OpenGMK uses `floor`); `mod` is `a − trunc(a / b) · b` (`0x52a71e`). The game does not use `div`.
* `&`, `|`, `^`, `~`, `<<`, `>>` go through `Round` to Int64, the result is signed. `repeat` uses `Round`. `sign` is exact, without a tolerance.
* `break` / `continue` outside a loop end the code.
* `x / 0` in an expression is the error "Division by 0.", the event is cut off. **`x /= 0`** (`0x52bab4`) is not: the result of the operation `0x52a4e0` is not checked, `x` keeps its old value, the code goes on, there is no message. In the game this is `scrCountMobilityScore` (the level with the biker, `global.kills = 0`); the engine gives NaN, but the value is not used further.
* An assignment (`0x52b7c4`): the left side (object, index) → the right side → for `+=` and the like reading the variable → the operation → writing. The game has no scripts on the right side of `+=`, so the order cannot be observed.
* A script (`0x52cf9c`): `argument0..15` are always available, those not passed are `0`; after the call the former ones come back. `alarm[n] = x` (`0x5284c4`) uses `Round`; `n` outside 0…11 is `alarm[0]` (the game only has 0…2).
* An array index that does not exist is the error "Unknown variable … or array index out of bounds", like a variable that is not set.
* Resources with the same name (the game has 15: 4 objects, 8 sprites, a background, a script, a font): a name means **the first by index** (`0x4b1324`, `0x4a83a8`, `0x4b223c`, `0x48b7a0`, `0x52cf04`), and `resolve.py` does the same.
* `string()` of a fraction is `FloatToStrF(ffFixed, 10, 2)`: two digits; an integer has no point.

### 13.6. Other

| Function | Address | Rule |
|---|---|---|
| `make_color_hsv` | `0x554cdc` → `0x49be98` | the arguments go through `Round`, modulo 256; the result **drops the fraction**, so `(0, 0, 30)` gives 29. `src/gm/hsv.c` uses integers and matches the x87 on all 2^24 inputs |
| `merge_color` | `0x554eac` → `0x49c148` | `Round(c1 · (1 − a) + c2 · a)` per channel, as in the runtime |
| `ds_list_shuffle` | `0x57663c` | **8 · n** swaps of two random places, 16 · n steps of the generator (OpenGMK: n − 1 swaps). In the game it is the list of bonuses |
| `ds_list_sort` | `0x576560` | insertion sort; in descending order it also swaps equal ones. All four in the game are ascending |
| `string_width`, `string_height` | `0x54ba0c`, `0x54bad4` | at least 1; `#` → `\r`, `\#` → `#`; a final `#` does not add a line |
| `instance_destroy` | `0x4d86c0` | the Destroy event, then the mark; without checking whether it is already destroyed (the game has no Destroy events) |
| Outside Room | `0x53d00c` | without a sprite by `x`, `y`, not by the bbox. In the game only bullets have this event, the runtime does not distinguish this case |
| Alarm | `0x53ce80` | `alarm >= 0` → −1; if it became 0, the event. Only for objects that have this event |
| Animation End | `0x540940` | `Floor(image_index) >= frames` → subtract; without a sprite there are 0 frames, so the event comes on every step |
| `game_restart` | `0x540698`, `0x5405dc` | Room End, Game End, global variables from scratch, `Randomize`, the first room. The counter of instance numbers `[0x5af2c8]` and the flags `room_set_persistent` (a field of the resource) are **not reset** |
| `surface_reset_target` | `0x5580e4` → `0x4a2ba8` | the port and the projection cover the whole window, (0, 0, 1200, 768) without a tilt, and **not** the camera that was there. One place in the game depends on this, the text of `objDateRewind` that appears over 100 showings in Create; with the camera of the previous room it was off the screen (`draw.c: window_view`) |
| `surface_create` | `0x4a28e4` | the first free place from 0; there is no limit (`objTitle` leaves three surfaces for every entry into the menu) |
| drawing | `0x4c0b10` | every visible view runs all Draw events (`rmBikeEnding` has two); the number of instances is checked every time (`0x4c08c3`), so an instance created in Draw is drawn in the same frame (the phone after the mansion's boss, `objBossPhone`) |
| after `room_goto` | `0x4b37ac` | no event starts until the end of the frame; the current one goes on |
| a tile and an instance of the same depth | `0x4c0683` | the instance comes first |
