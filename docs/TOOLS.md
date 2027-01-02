# Інструменти й команди

Усі команди — з кореня репозиторію. Методика вимірів — [PERFORMANCE.md](PERFORMANCE.md), відомі пастки — [PITFALLS.md](PITFALLS.md). Щоб лише зібрати гру, досить розділу 1.

## 1. Збірка

```bash
# середовище PS2 (для make, nm, objdump, addr2line)
export PS2DEV=/usr/local/ps2dev PS2SDK=/usr/local/ps2dev/ps2sdk GSKIT=/usr/local/ps2dev/gsKit
export PATH=$PATH:$PS2DEV/bin:$PS2DEV/ee/bin

tools/build_all.sh [--clean] [--no-ps2] [--jobs N]     # усе з чистої копії гри: дані → код → тести → PC → PS2 → nmcheck

# те саме по кроках
python3 -I tools/gm7dec/extract_all.py raw_dump/HotlineMiami_Original.exe --wad raw_dump/wad_assets/GL   # → build/extracted/
python3 -I tools/gm7dec/steam_icons.py --steam "/mnt/c/Program Files (x86)/Steam"   # значки досягнень із кешу Steam (раз відкрити в Steam список досягнень гри)
make -f Makefile.pc gen                                # GML → C, дані рантайму і звук → build/game/
make -f Makefile.pc -j8                                # → build/pc/{hm_headless,hm_sdl,hm_gssim}
make -f Makefile.ps2 -j8 && make -f Makefile.ps2 nmcheck            # → build/ps2/hm_engine.elf
make -f Makefile.ps2 -j8 DEBUG=1 && make -f Makefile.ps2 nmcheck DEBUG=1   # → build/ps2_debug/ (HM_DEBUG: ключі, виміри)
make -f Makefile.win -j8                               # → build/win/hm_sdl.exe (SDL2 — tools/fetch_sdl2_mingw.sh)
```

* **WAD порту Updated** (для `--wad`, лише довідник): `python3 -I tools/unpack_wad.py ШЛЯХ/HotlineMiami_GL.wad` → `raw_dump/wad_assets/` (запускати з кореня).
* **Видання GOG** дає ту саму гру: `tools/gm7dec/editions.py` зводить його дані до Steam ([EXE_FORMAT.md](EXE_FORMAT.md)). Для тесту обох копій поклади `HotlineMiami_Original.exe` і `HotlineMiami_GL.wad` з GOG у `raw_dump/gog/`.
* **Музика** — `*.ogg` з теки гри, скопійовані в `raw_dump/music/`; для перекодування потрібен `ffmpeg`. Без них `gen` попередить, і гра буде без музики. Лише звук: `python3 -I tools/gmlc/pack_audio.py` → `build/game/{sfx.bin,music/,gm_sounds.inc}`; `--sound exe` — ефекти за моделлю старого exe замість Updated (D-88).
* **Звук на консолі** читається з теки ELF: `Makefile.ps2` кладе туди `sfx.bin` і `music/` (жорсткі посилання на `build/game`). ELF, скопійований деінде без них, працює без звуку.
* `make` у корені — обгортка над `Makefile.ps2` з `nmcheck`; `CRT=1` — збірка 240p (D-78).
* `tools/run_ps2link.sh` не редагувати, поки через нього йде гра: bash дочитує скрипт із диска, і завершення (копія запису) падає.
* `make clean` стирає `build/ps2*/`. Записи вводу `*.rec` і збереження `*.dat` звідти спершу копіюються в `build/ps2link/rec/`.
* Інша тека збірки — `OUT=…`; еталон для порівнянь — збірка HEAD з `git worktree` (`build/game` туди — символічним посиланням).
* Санітайзери: `make -f Makefile.pc -j8 OUT=build/pc_asan CC="gcc -fsanitize=address,undefined -fno-omit-frame-pointer"`. `DOUBLE=1` — дійсні числа як у GM.

## 2. Тести й звірки

| Команда | Що перевіряє |
|---|---|
| `python3 -I tools/run_tests.py [-j 10] [підрядок …]` | усі три набори нижче паралельно, кожен тест — окремий процес (≈ 2.5 хв); підрядок відбирає за «файл.Клас.метод» |
| `python3 -I -m unittest discover -s tools/gm7dec/tests` | декомпілятор |
| `python3 -I -m unittest discover -s tools/gmlc/tests` | транспілятор, рантайм, симулятор GS (≈ 6 хв; потрібен `build/game`) |
| `python3 -I -m unittest discover -s tools/tests` | компонування PS2, обрізання записів, звук: рівні, ефекти, голоси й буфер музики на моделі SPU2 |
| `python3 -I tools/all_rooms.py [--show] [--room ІМ'Я]` | усі 152 кімнати на ПК без падінь; дозволені помилки — лише з доказом (`ALLOWED`) |
| `python3 -I tools/gmlc/check_all.py` | розбір усього GML і перелік функцій |
| `python3 -I tools/gmlc/refcmp.py [кімната …] [--frames N] [--bots 1,2] [--save saves.dat] [--rewind 200] [--cover [шаблон]]` | **рушій проти еталона**: оригінальний GML за правилами раннера виконує `refgm.py` (Python, `double`, без транспілятора й `src/gm`); бот `refbot.py` грає, і на кожному кадрі порівнюється весь стан — кімната, генератор, порядок інстансів, усі їхні поля та змінні. Розкладка exe. Одна кімната, 4000 кадрів ≈ 20 с; усі 152 з двома ботами по 5000 ≈ 20 хв. `--rewind N` — бот входить у кімнату як у грі, знає бої з босами й після смерті відмотує стан (до N разів), тож проходить рівні до кінця; у рушій іде лише остання спроба, від початку. Так 16 000 кадрів ≈ 1–5 хв на прогін. Ввід прогону з розбіжністю — `build/refcmp/`. Повна звірка — нижче |
| `tools/scenarios/state_hashes.sh [БІНАРНИК]` | хеш стану в 7 сценаріях проти еталона `tools/scenarios/state_hashes.txt` |
| `tools/scenarios/gssim_shots.sh БІНАРНИК КАТАЛОГ` | 21 кадр рендера PS2 в симуляторі — `cmp` із кадрами збірки HEAD |
| `tools/scenarios/surf_hashes.sh` | хеші програмних поверхонь |
| `python3 -I tools/perf/drawcmp.py СТАРЕ_ДЕРЕВО` | стан гри й кожен виклик малювання проти іншого дерева (`git worktree`), ≈ 1 хв |
| `python3 -I tools/perf/scenecmp.py СТАРИЙ_hm_gssim` | кадри 13 сцен у симуляторі GS, ≈ 2 хв |
| `python3 -I tools/perf/aheadcmp.py [сцена …]` | показані кадри з конвеєром кадрів (D-92) і без нього, у симуляторі GS |
| `python3 -I tools/perf/rooms_hash_cmp.py СТАРИЙ_hm_headless` | хеші стану в усіх кімнатах, з переходами й завантаженням чекпойнта |
| `python3 -I tools/floorcheck.py КІМНАТА файл.ppm` | запечена підлога (`--dump-surf`) проти плиток кімнати |
| `python3 -I tools/cmp_shots.py pc.ppm gs.ppm` | лише пара ПК ↔ PS2 (масштабує); два кадри `hm_gssim` порівнювати `cmp` |

**Повна звірка з еталоном** — `refcmp.py --bots 1,2 --frames 16000 --rewind 200` (≈ 65 хв на 10 процесах). З типовими ключами (4000 кадрів, без перемотки) два прогони з 304 розходяться завжди: `rmScoreDetails` бот 1 і `rmHouse1Upstairs` бот 2. Бот стрибає туди без назви рівня й без файла маски, код гри падає з помилкою, далі еталон обриває подію, а рушій — ні. У грі такого шляху немає.

## 3. Запуск на ПК

```bash
./build/pc/hm_sdl --scale 0.75                                      # гра у вікні; клавіші — на початку main_sdl.c
./build/pc/hm_sdl --hidden --quiet --autoA 20 --goto 340:rmTrainstationEntrance --exit-after 700 --shot 690:build/shots/a.ppm
./build/pc/hm_headless 1000 --autoA 20 --trace objPlayerMouse --trace-frames 900-950    # лише логіка
./build/pc/hm_gssim 701 --autoA 20 --quiet --goto 340:rmTrainstationEntrance --shot 690:build/shots/gs.ppm   # рендер PS2
tools/run_win.sh --scale 0.75 --record rec1.txt                     # Windows-збірка: геймпад працює лише тут (D:\ps2\hm_pc)
```

Розкладка: `hm_sdl`, Windows і PS2 — PlayStation (D-71); `hm_headless` і `hm_gssim` — exe. Записи й сценарії з PS2 на ПК відтворювати з `--layout ps`.

### Спільні ключі (`hm_headless`, `hm_sdl`, `hm_gssim`, PS2 `DEBUG=1`; не кожен є в кожній програмі)

| Ключ | Дія |
|---|---|
| `--autoA N` | натискати × (A) кожні N кадрів — пройти меню |
| `--press A@340,LX=32767@900-930` | сценарний ввід; `LY=32767` — вгору |
| `--goto F:КІМНАТА` / `F:#ІНДЕКС` | перехід на кадрі F (у `hm_gssim` і на PS2 — до 4 разів); індекс — для однойменних `room0` / `room1` |
| `--carry F:КІМНАТА` | перехід через вихід, зі станом гравця, як у грі |
| `--leave F:КІМНАТА` | вийти самому: ворогів немає, гравець у виході, далі вирішує лише гра; `F:@car` — кінець рівня біля машини. Тест — `test_exits.py` |
| `--story` | пройти гру самому: від меню до титрів, фіналу Байкера й назад у меню (≈ 57 000 кадрів, з `--autoA 20`). Тест — `test_story.py`; є і в `hm_gssim`, і в збірці HM_DEBUG |
| `--rec-ver N`, `--dump-vars F` | правила запису вводу версії N; усі змінні всіх інстансів у кадрі F |
| `--gset ІМ'Я=ЗНАЧЕННЯ` | глобальна змінна перед переходом (`@кімната` — індекс) |
| `--layout ps\|exe` | розкладка геймпада |
| `--logo` / `--no-logo` | заставка Abstraction Games (D-94, +128 кадрів до меню). У `hm_sdl` і на PS2 вона є типово, але не з `--goto`, `--press`, `--scenario`, `--autoA`, `--carry`, `--restart-at`, `--room`, `--shot`; у `hm_headless` і `hm_gssim` — лише з `--logo`; `--replay` вирішує за рядком `L` запису |
| `--record ФАЙЛ` / `--replay ФАЙЛ` | запис / відтворення вводу (`HMREC 22`; старіші записи відтворюються з тодішніми правилами вводу й семантикою рантайму) |
| `--save ФАЙЛ` | збереження гри `saves.dat` (маски, рівні, зброя, оцінки) з файлу й назад у нього, а `volume.dat` (гучність музики, моно, роздільність) — у `ФАЙЛ.vol`, `trophies.dat` (досягнення, D-97) — у `ФАЙЛ.ach`; з `--replay` — лише читання. |
| `--restart-at F` | `game_restart` на кадрі F |
| `--seed N` | зерно генератора; інструменти без ключа беруть 0, `hm_sdl` і PS2 без ключів — випадкове |
| `--hash-every N` | рядки `shash` для `tools/shash_diff.py` |
| `--obj-log СПИСОК\|all` | журнал створення й знищення інстансів |
| `--gc-stress` | збирання рядків щокадру |

**Лише `hm_headless`:** `--wav ФАЙЛ` (мікс моделі SPU2), `--snd-log` (команди звуку з кадром), `--hash F0-F1` (один діапазон), `--trace`, `--trace-all`, `--trace-frames`, `--dump F`, `--room`, `--path-stat`, `--mem-stat F`, `--save-at F` / `--load-at F` / `--load-every N:F`, `--room-restart-every N:F`, `--prof F0-F1`, `--selftest`.

**Лише `hm_gssim`:** `--shot F:файл` (≈ 16 за прогін), `--bilinear` (білінійна вибірка GS; типово вимкнена — знімки й хеші як раніше), `--mode 0…6`, `--late` (пізнє DMA), `--ahead 0\|2\|3` (конвеєр кадрів D-92: вимкнено, типово / завжди / то вмикати, то вимикати), `--flip-hash N0-N1` (хеш кожного показаного кадру за номером показу), `--raster-from F` (довгий запис: малювати лише з кадру F), `--lang-at F:en` (з кадру F показувати цією мовою: запис до того йде своєю, тож не розходиться), `--rtz` (округлення до нуля, як FPU EE), `--soft-surf`, `--abin-off` (площина альфи P на кожен виклик), `--frame-stat F0-F1`, `--gsprof`, `--tex-kb`, `--tc-slots`, `--px-log`, `--px-calls`, `--dump-surf F:префікс`, `--surf-hash`, `--dyn-ref`, `--cow-test`, `--no-raster`.

**Лише `hm_sdl`:** `--mute`, `--scale`, `--fullscreen`, `--hidden`, `--exit-after N`, `--shot F:файл.ppm`, `--shot-refresh N:файл.ppm` (також `hm_gssim`).

### Лише PS2 `DEBUG=1`

| Ключ | Дія |
|---|---|
| `--mode N` | режим екрана: 0 letterbox, 1 обрізання 1.75×, 2 letterbox із корекцією пропорції ТВ, 3 — 240p (D-78), **4 — «ціле 2×», типовий (D-80)**. Головніший за збережений вибір; у грі — OPTIONS → RESOLUTION (D-90) |
| `--card СЛОТ1,СЛОТ2[,ПИТАННЯ]`, `--card-busy F0-F1`, `--card-fail F0-F1:КОД[:СЛОТ]` (`hm_gssim`) | умовні Memory Card для знімків екрана карт, значка й повідомлень (`card_demo.c`), напр. `--card ours:14,save:3` |
| `--ram-hold КБ` (PS2), `--ram-kb КБ` (`hm_gssim`) | штучна нестача RAM: забрати частину купи / область тайлів заданого розміру |
| `--bench-soft N` | мікробенчмарк програмного малювання і самоперевірка швидких копій (`blit_selftest`) на справжньому EE |
| `--quit-exit` | після EXIT GAME — справжній вихід у браузер і під час запуску з `host:` (перевірка виходу в PCSX2). Без ключа гра з `host:` друкує `quit done` і чекає, а `run_ps2link.sh` повертає консоль у PS2Link |
| `--mc` | збереження на Memory Card (D-91). Без ключів запуску карта діє завжди, з будь-якими іншими ключами — лише з цим. Разом із `--save` головніше збереження на карті: гра починає з нього й оновлює файл; на порожню карту переноситься файл. Далі гра пише в обидва місця |
| `--scenario ІМ'Я` | сценарій із `tools/scenarios/`, вбудований у збірку |
| `--ff F` | до кадру F без показу (≈ 100 кадрів/с; екран стоїть); біля знімків `--vshot(s)` показ вмикається сам, тож ключі поєднуються |
| `--hold F` | зупинити логіку після кадру F |
| `--vshot F:файл`, `--vshots F0-F1/КРОК:префікс` | знімки з VRAM консолі; наприкінці журналу — `[shot] all done` |
| `--quiet F0-F1`, `--prof`, `--slow МКС`, `--sample F0-F1`, `--sample-ev ОБ'ЄКТ,ТИП`, `--pcr`, `--gsprof`, `--opt-off БІТИ` | виміри — [PERFORMANCE.md](PERFORMANCE.md) |
| `--draw-stats`, `--bench-soft N`, `--kick-kb N` | лічильники малювання, мікробенчмарк растеризатора, розмір частин черги GS; тисячі — конвеєр кадрів (D-92): `1128` — вимкнено, `2128` — у важких сценах (типово), `3128` — завжди |

Кнопки на консолі (лише `DEBUG=1`): SELECT + R3 — рядок вимірів (ключ `--no-overlay` — без нього від початку, для знімків), SELECT + □ — час GS за категоріями, SELECT + △ — кеш тайлів.

## 4. Справжня консоль (PS2Link)

```bash
tools/run_ps2link.sh --args "--goto 340:rmTutorial --autoA 20" --seconds 60           # збірка DEBUG, запуск, журнал
tools/run_ps2link.sh --elf build/ps2_debug/hm_play.elf --seconds 14400 \
    --log build/ps2link/play2.log --args "--record play2.rec --hash-every 600"        # запис гри
tools/run_ps2link.sh … --until 'stat f=1260' --reset-after                            # зупинитись за рядком журналу
```

* **Мережа:** PS2 — `192.168.1.10`, прямий кабель до адаптера Windows `Ethernet` зі статичною `192.168.1.1/24`. Повернути мережу Windows, як була: `netsh interface ipv4 set address name=Ethernet dhcp`.
* **Журнал:** консоль шле його по UDP на Windows; `tools/ps2link/udp_relay.py` (Python для Windows) пише файл і пересилає у WSL. Обгортка запускає й зупиняє ретранслятор сама.
* **Файли:** `host:` — тека, з якої запущено `ps2client`, тобто тека ELF. Запис для `--replay` треба спершу покласти туди.
* **Аргументи:** разом ≤ 256 байтів і ≤ 15 штук (обгортка перевіряє). Довші затирають пам'ять рушія.
* **PS2Link** — v1.9.1 з USB (`mass:/ps2link/`). Одна з новіших девелоперських збірок інколи не доставляла `reset`, і консоль доводилось перезавантажувати.
* **Між прогонами** — пауза ≈ 8 с. Код 124 (тайм-аут) — нормальний для гри, що не завершується.
* **Записи гри** — `build/ps2link/rec/` (поза git: повторити їх не можна, `make clean` їх не чіпає). Простої меню вирізає `python3 -I tools/trim_rec.py старий.rec новий.rec`.
* **Без ПК** — розділ 5.

Рядки журналу щосекунди: `[ps2] stat` (час кадру, RAM, відмови `malloc`), `[ps2] gs` (fps, час GS), `[ps2] plat` (виклики малювання), `[ps2] ram` (проміжок між купою й тайлами, `gap_min_kb`), `[ps2] stack` (пік стека), `[snd]` (звук: запуски, голоси, `underruns` — половини буфера музики, які файл не встиг заповнити, `late` — кадри, коли IOP ще був зайнятий, `gap` — найдовша перерва насоса музики, мс: понад 171 — чути повтор, `chunks` — половини буфера з музикою, 5.86 за секунду). Помилки гри — `[gm] ERROR`.

## 5. Запуск без ПК: флешка й образ диска

```bash
tools/copy_usb.sh E                                        # флешка: E:\HM\ → uLaunchELF: mass:/HM/hm_engine.elf
python3 -I tools/make_iso.py                               # образ DVD → build/hotline_ps2.iso (1032 МБ); --elf, --no-music, --list
tools/copy_usb.sh --iso E                                  # той самий образ → E:\DVD\ для OPL
```

Гра читає `sfx.bin` і музику звідти, звідки запущено ELF (`argv[0]`; правила — `src/platform/snd/dev_path.h`). З усього, крім `host:`, вона спершу скидає IOP і вантажить власні драйвери (`boot_dev.c`); невідомий завантажувач — шукає `mass:/HM/`. Флешка — FAT32 або exFAT (exFAT перевірено на консолі, FAT32 — у PCSX2; старий `usbhdfsd` exFAT не бачить). Рядки журналу — `[boot]`, `[res]`, `[snd] init`.

**Що лежить на флешці й диску:** стиснутий ELF (`make packed` → `build/ps2/hm_packed.elf`; на флешці — `hm_engine.elf`), `sfx.bin`, `music/` і **`art.bin`** — текстури після заставок, у release їх в ELF немає (`EXT_ART`, `res_load.c`). `art.bin` мусить бути від тієї самої збірки: чужий або відсутній гра показує написом на екрані. `DEBUG`-збірки тримають усе в ELF, тож збережені `hm_playNN.elf` самодостатні; `DEBUG=1 EXT_ART=1` → `build/ps2_debug_art/`.

Перевірка в PCSX2:

```bash
tools/run_pcsx2.sh --iso build/hotline_ps2.iso --seconds 60 --shot build/shots/iso.png        # --boot-rom — через BIOS
mkdir -p build/usb/music && ln -f build/ps2_debug_art/hm_packed.elf build/usb/hm_engine.elf && ln -f build/ps2_debug_art/{sfx,art}.bin build/usb/ && ln -f build/game/music/*.hms build/usb/music/
python3 -I tools/make_usb_img.py build/hm_usb.img HM=build/usb                                 # образ флешки, FAT32
tools/run_pcsx2.sh --usb build/hm_usb.img --args "--autoA 20" --seconds 70                    # через tools/ps2boot — як uLaunchELF
```

Швидкість читання флешки на консолі (через PS2Link; лише читає, гру не запускає):

```bash
make -C tools/ps2boot OUT=$PWD/build/ps2boot usbtime
tools/run_ps2link.sh --elf build/ps2boot/usbtime.elf --until '\[usbtime\] done' --reset-after --seconds 150 \
    --log build/ps2link/usbtime.log --args "--bdm mass:/HM/hm_engine.elf mass:/HM/sfx.bin"       # без --bdm — старі драйвери, лише FAT
```

### Memory Card (D-91)

Запуск без ключів (`tools/run_ps2link.sh --elf … ` без `--args`, USB, release) зберігає гру на карту: тека `HOTLINE_PS2`, ≈ 65 КБ. Шукається порт 1, потім 2. Рядки `[mc]` у журналі: яку карту знайдено, що прочитано, кожен запис. Утриманий під час запуску SELECT повертає 480i, якщо збережено 240p.

## 6. Збирач для Windows

`HotlinePS2Builder.exe` — для гравця без Python, WSL і командного рядка: знаходить гру зі Steam або GOG, звіряє SHA-256 exe і WAD (`core.py: EDITIONS`), витягує дані, компілює гру й пише теку `HM` для флешки або `.iso` (за бажанням — з обкладинкою). На ПК із 16 потоками — 57 с, архів 72 МБ. Файлів гри в ньому немає.

```bash
tools/builder/make_dist.sh            # у WSL → D:\ps2\hm_builder\HotlinePS2Builder.zip і stage\HotlinePS2Builder (HM_BUILDER_DL — інша тека)
tools/builder/make_dist.sh --stage    # лише engine і toolchain, без .exe
```

* **Склад:** `engine/` — `tools`, `src`, `lang` із git, `recipe.json`, готові `hm_audio.exe` і `hmsnd.irx`; `toolchain/` — потрібні 626 файлів ps2dev v2.0.0 для Windows (той самий реліз, що й у WSL) і вісім DLL з MSYS2; `_internal/` — Python 3.14 і Pillow (PyInstaller). Адреси й контрольні суми — `make_dist.py: PINNED`.
* **Посібник гравця** — `docs/user/GUIDE.en.md`, `GUIDE.uk.md`; в архів ідуть як `.txt` (`tools/builder/guides.py`). Змінив один — зміни й другий.
* **Команди збірки** беруться з `make -n -B -f Makefile.ps2` (`recipe.py`): правила компіляції — лише в Makefile. Нова команда в Makefile, якої рецепт не знає, — помилка `make_dist.sh`, а не тиха пропажа.
* **Скрипти рушія** виконує консольний двійник `HotlinePS2Builder-cli.exe --run СКРИПТ`; увесь конвеєр без вікна — `HotlinePS2Builder-cli.exe --cli --usb ТЕКА --iso ФАЙЛ --opl ТЕКА --cover ФАЙЛ.pdf` (кожен ключ — окремо чи разом). Журнал — `HotlinePS2Builder.log` поруч.
* **Проти збірки у WSL** (2026-12-29): згенерований код, банк звуків і вся музика — байт у байт; об'єктів — 58 із 62 (у `runtime.o` дві зайві інструкції в `gm_frame`, решта — назви LTO), гарячих функцій зсунуто 0; стиснені дані інші (zlib-ng у Python для Windows). Образ проходить до меню в PCSX2.
* **Обкладинка** — `python3 -I tools/opl_art.py --steam ТЕКА_STEAM --fetch --opl E: --print cover.pdf`: `ART/HMPS_000.01_*.png` (`COV` 140×200, `ICO` 128×128, `BG` 640×480, `LGO`), `CFG/HMPS_000.01.cfg` і PDF на дві сторінки A4. Картинки — з кешу Steam або з його сервера (`raw_dump/steam_art`, поза git), без них малюється власна обкладинка. Не вийшло — збірка однаково успішна, з попередженням. Знаків Sony в репозиторії й архіві немає: смуга згори — звичайний текст, а свої `front.png` і `spine.png` беруться з `raw_dump/logos` (у збирача — тека `logos` поруч).
* Шлях до програми — лише латинськими літерами (GCC для Windows інакше не знаходить своїх файлів): збирач каже про це сам.

## 7. Локалізація

```bash
python3 -I tools/loc/build_editor.py                       # → build/loc/editor.html: відкрити у Chrome або Edge, зберігати в lang/uk.po
make -f Makefile.pc gen && make -f Makefile.pc -j8         # збірка з перекладом; є хоч один запис — з'являється OPTIONS → LANGUAGE
python3 -I tools/loc/extract.py --list                     # усі рядки з ключами й місцями в коді
python3 -I tools/loc/check.py [мова …]                     # рядки, ширші за своє місце на екрані, — в усіх мовах
python3 -I tools/loc/screens.py [--langs "ru fr"] [--scenes "info mask"] [--mode 4] [--replay ЗАПИС.rec --every 6]   # те, що справді на екрані: обрізане, накладене, без літер
python3 -I tools/loc/pseudo.py                             # псевдопереклад: той самий текст українськими літерами
HM_LANG_PO=build/loc/pseudo.po python3 -I tools/gmlc/pack_data.py -o ТЕКА     # дані з іншим файлом перекладу
```

Новий рядок у перекладі — `#` (у редакторі ще й Shift+Enter). Ставити його самому треба лише в назві частини (`rmPart`). Назви глав на картці, глави у виборі, нову зброю й описи досягнень рушій сам ділить на два рядки, якщо переклад ширший за екран (`lang.c: gm_two_rows`); у самих цих назвах `#` не ставити — вони стоять і в рядку рахунку. Редактор показує той самий перенос і попереджає лише про те, що справді не вміститься. `build_editor.py ФАЙЛ` — зібрати сторінку в інше місце; чернетка браузера головніша за `lang/uk.po`, з файлу береться лише те, чого в ній немає.

**Мови Updated (D-105).** Французька, португальська, іспанська, російська, німецька, польська і японська збираються самі з `build/extracted/wad_lang.json` і `wad_fonts/` (`extract_all.py` бере їх із копії гри). `lang/<мова>.po` — лише те, чого в порту немає або що не вміщується: такий запис важливіший за рядок порту. Нова мова чи знак — `tools/gmlc/pack_lang.py`: `LANGS` (номер мови в збереженні; лише дописувати), `MENU` (порядок у меню), `INT_CHARS` (128 знаків шести європейських мов). Знаків японської в кожному шрифті рівно стільки, скільки ним малюють (`ja_chars`); слова з ієрогліфом, якого у шрифтах порту немає, генератор не пропустить.

**Написи на екрані** (`screens.py`): `hm_gssim --text-log ФАЙЛ[:N]` пише кожен рядок тексту з матрицею «піксель шрифту → піксель view», а скрипт за атласами рахує, де чорнило. Усі сцени дев'ятьма мовами — ≈ 1 хв, година запису — ≈ 20 с на мову. Режими `--mode`: 3 — 240p, 4 — 480i (обидва показують 320 із 399), 0 — усе поле. «Поверх» на 2–8 пікселів — здебільшого діакритика сусідніх рядків меню й шари назв; дивитися на те, чого немає в англійській. «Інакше» — напис літерами гри стоїть не там, де в той самий кадр англійською (назви порт не перекладає); законно відрізняються лише літера оцінки за довшим словом, «LOCKED» і «pkt». Список бонусів у сцені — `--list-add 0:текст`. Нова накладка для написів, які порт лишає англійськими, — `hud_anchor.py: BASE_FONTS`.

Ключі всіх програм: `--lang en|uk|fr|pt|es|ru|de|pl|ja` (діє й для старих записів: `--replay play15.rec --lang uk`); `hm_headless --lang-log` друкує показані рядки без перекладу (`[lang] miss`) і знаки, яких немає в поточному шрифті (`[lang] no glyph`). Мова в збереженні — останній рядок `*.vol`; у запису — рядок `U`, а записи до HMREC 21 пункт LANGUAGE перемикає між англійською й українською. Перевіряти переклад окремою копією дерева: `build/game` один на всі збірки.

## 8. PCSX2

```bash
tools/run_pcsx2.sh --debug --args "--autoA 20 --goto 340:rmDream1 --hold 700" --seconds 40 --shot build/shots/x.png
tools/run_pcsx2.sh --elf build/ps2_verify_d/hm_engine.elf --turbo 4 --seconds 175 --args "--replay rp.rec --save rp.dat"  # вчетверо швидше: витоки пам'яті
tools/run_pcsx2.sh --debug --cards a.ps2,b.ps2 --args "--mc --goto 2:rmMenu"          # карти у двох слотах (створюються порожніми)
```

Карта пам'яті профілю — `PCSX2\memcards\hm_card.ps2`, її створює вже відформатованою `tools/pcsx2_card.py`; вміст: `python3 -I tools/pcsx2_card.py КАРТА.ps2 --list` (`--get ШЛЯХ` — файл у stdout). Почати з порожньої карти — видалити файл.

Скрипт має окремий профіль, `D:\ps2\hm_engine_profile`: ваші налаштування PCSX2 не змінюються, закривається лише цей екземпляр. `--sw` — програмний рендерер. З `--seconds` емулятор беззвучний; `--sound` — зі звуком і без розтягування часу (порівняння з `hm_headless --wav`, запис виходу — `tools/audio/win/loopback.cs`; рівні OpenAL порту — `openal_level.cs` поруч). Кеш EE і час GS емулятор не моделює, тож швидкість міряти лише на консолі.

## 9. Реверс раннера

* Пошук вбудованої функції: `python3 -I tools/gm7dec/find_builtin.py raw_dump/HotlineMiami_Original.exe ІМ'Я`; результати — [GM7_RUNNER.md](GM7_RUNNER.md).
* Дизасемблер раннера з підписами рядків, сталих і вбудованих функцій — `build/re_gm7/` (поза git), запускати з цієї теки: `python3 -I d.py f 0xАДРЕСА` — функція, `d.py x 0xАДРЕСА` — хто посилається, `d.py s текст` — рядки; `m.py ІМ'Я` або `m.py 0xАДРЕСА` — стисло.
* OpenGMK: `https://raw.githubusercontent.com/OpenGMK/OpenGMK/master/<шлях>` — `gm8emulator/src/game.rs`, `game/{events,movement,draw}.rs`, `instance.rs`, `gml/{value,rand,kernel}.rs`, `render/opengl.rs`, `gm8exe/src/asset/font.rs`.
* Поведінку gsKit брати з дизасемблера зібраного ELF (`mips64r5900el-ps2-elf-objdump -d`): встановлена версія відрізняється від GitHub.
