# Сценарії вводу для замірів

Рядки для `--press` (`hm_headless`, `hm_gssim`, збірка PS2 `DEBUG=1` через `tools/run_pcsx2.sh --args`).

* `tutorial_combat.txt` — туторіал у бою (розкладка PS, разом з `--layout ps --autoA 20` на ПК; на PS2 розкладка PS типова):
  хода вгору до ворогів, удари R1 кожні 25 кадрів, рух ліворуч / праворуч / вниз, кров і тіла.
  Приклад (PS2): `tools/run_pcsx2.sh --debug --args "--autoA 20 --scenario tutorial_combat --slow 16600 --hold 2400" --seconds 55`
  **На PS2 сценарій передавати лише як `--scenario ІМ'Я`** (вбудований у збірку `DEBUG=1`, `src/platform/ps2/scenarios.S`):
  буфер аргументів стартового коду ps2sdk — 256 байтів на всі аргументи, довший `--press` затирає пам'ять рушія
  (журнал: `[ps2] ERROR args_bytes=…`). На ПК — `--press "$(cat tools/scenarios/tutorial_combat.txt)"`, як і раніше.

* `metro_kill.txt` (розкладка exe — `hm_headless` / `hm_gssim` типово), `metro_kill_ps.txt` (розкладка PS — типова на PS2),
  `metro_death.txt` (без тригерів, однаковий для обох) — перша кімната (R1.8.8, тест `test_first_room.py`). Запуск
  з `--goto 340:rmTrainstationEntrance` **без** `--autoA` (× натискається явно: меню до 390, далі × — добивання / рестарт).
  Подія за подією: `--obj-log objPlayer,objEnemy,objKnockedOut,objDeadBody,objWeapon,objWeaponThrow,objPlayerDead`.
  PS2: `tools/run_pcsx2.sh --debug --args "--goto 340:rmTrainstationEntrance --scenario metro_kill_ps --obj-log … --hold 900" --seconds 32`.

* `alley_hobo.rec`, `od4.rec` — записи гри автора (розкладка PS): бій на нижньому поверсі метро й бій рівня Overdose. Входи для
  `state_hashes.sh` і `tools/perf/abab.sh`; для запуску на консолі запис має лежати в теці ELF.

# Хеші стану

* `state_hashes.sh [БІНАРНИК]` — 7 сценаріїв `hm_headless` проти еталона `state_hashes.txt`; код 1 — є розбіжність.
* `surf_hashes.sh` — хеші програмних поверхонь (база проти нової збірки).

# Звірка кадрів

* `gssim_shots.sh БІНАРНИК КАТАЛОГ` — набір кадрів `hm_gssim` (бій туторіалу, також з `--late` / `--rtz`, метро, кімната сну,
  заставки, меню) для процедури «оптимізація без зміни картинки»: той самий набір зі збірки HEAD і з новою, порівняння `cmp`.
  На EE — знімки PCSX2 з `--hold` (після D-74 стабільні між запусками) або хеш програмних поверхонь:
  `--surf-hash 1168-1172,1478-1484,1819-1825,2093-2100,2400-2400` (рядки `[ps2] surfhash`), порівнювати між збірками.
