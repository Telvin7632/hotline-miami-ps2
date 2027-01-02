<p align="center"><img src="docs/images/banner.png" alt="Hotline Miami на кінескопному телевізорі: неофіційний порт для PlayStation 2" width="100%"></p>

# Hotline Miami для PlayStation 2

<p>
  <img src="https://img.shields.io/badge/платформа-PlayStation%202-ff2896" alt="платформа: PlayStation 2">
  <img src="https://img.shields.io/badge/код-C-00b4c8" alt="мова програмування: C">
  <img src="https://img.shields.io/badge/гра-9%20мов-ffb43c" alt="у грі дев'ять мов">
  <img src="https://img.shields.io/badge/ліцензія-GPL--2.0--only-8a4fff" alt="ліцензія: GPL-2.0-only">
</p>

*[In English](README.md)*

Неофіційний некомерційний порт Hotline Miami (2012) на PlayStation 2, мовою C, з PS2SDK і gsKit.

**Файлів гри тут немає.** Версію для PS2 ти збираєш сам із власної копії Hotline Miami, купленої у Steam або GOG.

Проєкт не пов'язаний із Dennaton Games, Devolver Digital, Abstraction Games чи Sony.

<table>
  <tr>
    <td><img src="docs/images/metro-uk.png" alt="перший рівень, метро" width="280"></td>
    <td><img src="docs/images/club-uk.png" alt="бій на танцполі" width="280"></td>
    <td><img src="docs/images/menu-uk.png" alt="головне меню" width="280"></td>
  </tr>
  <tr>
    <td><img src="docs/images/masks-uk.png" alt="вибір маски" width="280"></td>
    <td><img src="docs/images/fight-uk.png" alt="бій на нижньому поверсі метро" width="280"></td>
    <td><img src="docs/images/dialogue-uk.png" alt="розмова в лікарні" width="280"></td>
  </tr>
</table>

Картинки — кадри версії для PS2 у звичайному режимі 480i.

## Стан

Автор пройшов гру на справжній консолі від початку до титрів. Є:

- усі рівні, епілог і обидва бонусні рівні;
- керування та зміни в грі з оновленої версії Steam;
- музика, звук, вібрація, збереження на карту пам'яті, досягнення всередині гри;
- дев'ять мов: англійська, французька, португальська, іспанська, російська, німецька, польська, японська, українська (у копії з GOG японської немає);
- 480i, а для кінескопних телевізорів — 240p.

Гра розрахована на 60 кадрів на секунду. На справжній консолі в середньому 59, виміряно за 4.5 години гри.

## Відмінності від версії для ПК

**Картинка**

- **Видно меншу частину рівня**: 320×224 із 399×255 пікселів гри, приблизно 80 % ширини й 88 % висоти. Зате кожен піксель гри — рівно 2×2 пікселі екрана, тому картинка чітка. У 240p видно трохи більше, 320×240. Щоб глянути далі, утримуй L2.
- Рахунок, написи й текст зсунуто у видиму частину. Деякі довгі написи дрібніші або стоять у два рядки.
- Лише 4:3 і 60 Гц, також на консолях PAL. Широкого екрана і 480p немає.
- Кілька ефектів простіші: наприклад, дим за титрами малюється в меншій роздільності.
- У найважчих сценах картинка може з'явитися на кадр (1/60 с) пізніше після натискання кнопки.

**Звук**

- Ефекти збережено на 22 кГц, як у версії 2012 року, а не на 44 кГц, як в оновленій: у консолі мало пам'яті для звуку. Музика є вся.
- Можна вибрати стерео чи моно.

**Керування і збереження**

- Лише DualShock 2, з керуванням оновленої версії для PlayStation. Клавіатури й миші немає.
- Гра зберігається на карту пам'яті. Збереження з ПК не підходять.
- Немає таблиць лідерів і хмарних збережень. Досягнення — всередині гри, у Steam вони не потрапляють.

**Додано**

- Українська мова і режим 240p.
- Маска Рассел, яка в оновленій версії є лише на PlayStation.
- Бонусний рівень EXPOSED відкрито завжди.

Повний перелік із причиною кожної відмінності: [docs/DEVIATIONS.md](docs/DEVIATIONS.md).

## Як пограти

Є [збирач для Windows](https://github.com/Telvin7632/hotline-miami-ps2/releases), для якого не потрібно нічого програмувати. Він бере твою копію зі Steam чи GOG і робить теку для флешки або образ диска. У посібнику все від збирання до частих проблем: [docs/user/GUIDE.uk.md](docs/user/GUIDE.uk.md).

Потрібна Hotline Miami зі Steam або GOG (версія для Windows) і PS2, що запускає сторонні програми, або емулятор PCSX2.

Будь ласка, не викладай і не поширюй зібрану гру чи образи диска: у них є сама гра.

## Як це влаштовано

Логіку гри не переписано вручну.

1. `tools/gm7dec` читає `HotlineMiami_Original.exe` — гру на GameMaker 7.0 — і дістає скрипти, спрайти, кімнати та звуки.
2. `tools/gmlc` вносить зміни оновленої версії й переводить скрипти GML у C.
3. `src/gm` поводиться як раннер GameMaker 7.0. `src/platform/ps2` малює через Graphics Synthesizer і грає звук на IOP.

Окремий інтерпретатор тих самих скриптів на Python проходить кожну кімнату двома ботами й на кожному кадрі порівнює весь стан гри з портом.

## Збірка з коду

Потрібно: Linux або WSL, Python 3 з Pillow, GCC, SDL2 і ffmpeg. Для консолі ще [ps2dev](https://github.com/ps2dev/ps2dev) у `/usr/local/ps2dev`.

```bash
mkdir -p raw_dump/music
GAME="<Steam>/steamapps/common/hotline_miami"     # або тека копії з GOG
cp "$GAME/HotlineMiami_Original.exe" raw_dump/
cp "$GAME/"*.ogg raw_dump/music/
python3 -I tools/unpack_wad.py "$GAME/HotlineMiami_GL.wad"
python3 -I tools/gm7dec/steam_icons.py --fetch   # значки досягнень, з відкритого сервера Steam
tools/build_all.sh                  # дані, код, тести, збірки для ПК і PS2 (--no-ps2 — лише ПК)
./build/pc/hm_sdl --scale 0.75      # гра у вікні
```

Програма для консолі — `build/ps2/hm_engine.elf`. Усе про запуск і перевірку — [docs/TOOLS.md](docs/TOOLS.md).

## Документи

Кожен документ є ще й [англійською](docs/en/).

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — будова, межі пам'яті, правила коду
- [docs/TOOLS.md](docs/TOOLS.md) — збірка, тести, запуск на ПК, у PCSX2 і на консолі
- [docs/DEVIATIONS.md](docs/DEVIATIONS.md) — усі відомі відмінності від оригіналу та їхні причини
- [docs/PITFALLS.md](docs/PITFALLS.md), [docs/PERFORMANCE.md](docs/PERFORMANCE.md) — пастки PS2 і виміри
- [docs/GM7_RUNNER.md](docs/GM7_RUNNER.md), [docs/EXE_FORMAT.md](docs/EXE_FORMAT.md), [docs/UPDATED_PORT.md](docs/UPDATED_PORT.md) — результати дослідження

## Про помилки

Створи Issue і напиши, як запускав гру, на якому рівні та що робив. Не додавай файлів гри, образів диска чи зібраної гри.

## Ліцензія

Copyright (C) 2026 Telvin7632. Код — під GNU General Public License, лише версія 2: [LICENSE](LICENSE). Чужі частини — у [THIRD_PARTY.md](THIRD_PARTY.md).

Ліцензія стосується цього проєкту, а не Hotline Miami. Гра, її малюнки, музика й тексти належать їхнім власникам. Короткі цитати зі скриптів гри є там, де правка має знайти в них своє місце.
