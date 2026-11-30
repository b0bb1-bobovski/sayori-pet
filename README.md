# Sayori Desktop Pet (Сайори на рабочем столе)

Десктопный питомец в стиле BonziBuddy: чиби-Сайори ходит по рабочему столу, прыгает,
говорит в облачке и реагирует на мышь. Написан на чистом **C + GTK3** под Linux/X11.

## Возможности

- Полноценная физика: гравитация, воздушное сопротивление, трение о землю,
  отскоки от пола, стен и потолка рабочей области, squash & stretch при ударе.
- Инерция: схватите и размахнитесь — Сайори полетит и будет отскакивать.
- Управление:
  - **Мышь:** перетаскивание с броском, клик — тычок/подскок, двойной клик — сильный подброс.
  - **Клавиатура:** включите «Управление с клавиатуры» в меню (ПКМ) или в трее,
    кликните по Сайори и используйте `←/→` или `A/D` (ходьба), `↑/W/Пробел` (прыжок),
    `↓/S` (быстрое падение).
  - **Следование за мышью:** режим в меню/трее, Сайори идёт к курсору.
- Мягкая тень, которая уменьшается и бледнеет с высотой.
- Облачко с «печатающимся» текстом, скруглённые углы и хвостик.
- Сердечки-частицы при кликах, ударах и отскоках.
- Иконка в трее и контекстное меню (ПКМ): Поговорить, Подбросить, Погулять,
  Следовать за мышью, Управление с клавиатуры, Спрятать, Выход.
- Клики проходят сквозь прозрачные области (XShape), окно всегда поверх других.
- Автоматическая адаптация к рабочей области (учитывается панель/док).

## Зависимости

- gcc, make
- GTK3 (dev), X11, Xext
- python3 + Pillow (только для конвертации спрайта при сборке)
- Рекомендуется композитор (picom/compton) для сглаженной прозрачности и теней.

Ubuntu/Debian:

```bash
sudo apt-get install build-essential libgtk-3-dev libx11-dev libxext-dev python3-pil
```

## Сборка и запуск

```bash
make          # соберёт ./sayori_pet и сгенерирует build/sayori_sprite.h из assets/
./sayori_pet  # запуск
make run      # то же самое
```

Спрайт конвертируется в C-массив (`tools/sprite_to_header.py`), поэтому PNG/WebP
не нужен во время работы и не требуется загрузчик растровых изображений gdk-pixbuf.

## Управление

| Действие | Как |
|---|---|
| Перетащить / бросить | ЛКМ по Сайори и движение, отпустить с ускорением |
| Тычок / подскок | ЛКМ клик |
| Сильный подброс | Двойной клик ЛКМ |
| Меню | ПКМ по Сайори |
| Клавиатура | Включить режим, кликнуть по Сайори, затем стрелки/WASD/Пробел |
| Показать/скрыть | Клик по иконке в трее |

## Настройки

ПКМ по Сайори (или трей) → **Настройки…** открывает окно с вкладками, где можно
настроить буквально всё. Кнопки: **Сброс** (вернуть значения по умолчанию в форме),
**Применить** (применить и сохранить), **Закрыть**.

- **Физика:** гравитация, сопротивление воздуха, трение, отскок от пола/стен/потолка,
  макс. скорости, сила прыжка, множитель силы инерции (бросок), сглаживание
  перетаскивания, скорость ходьбы, силы тычка и двойного клика.
- **Поведение:** пауза до действия (мин/макс), дистанция следования, скорость текста
  в облачке, время показа облачка, макс. сердечек, вкл/выкл сердечки, тень и её
  непрозрачность, случайные действия.
- **Управление:** ускорение с клавиатуры, вкл/выкл управление с клавиатуры и
  следование за мышью.
- **Внешний вид:** масштаб Сайори (0.4–2.0, спрайты пересобираются на лету),
  «всегда поверх окон».
- **Реплики:** тумблер включения, таблица с кнопками Добавить/Изменить/Удалить и
  многострочное поле (одна строка = одна реплика) с кнопкой «Применить из текста».

Настройки хранятся в `~/.config/sayori-pet/settings.ini` и загружаются при старте.

## Структура проекта

```
sayori_pet/
├── src/main.c                  # всё приложение (физика, рендер, UI)
├── tools/sprite_to_header.py   # конвертация спрайта в C-массив
├── assets/sayori_chibi.png     # исходный спрайт
├── Makefile
└── build/sayori_sprite.h       # генерируется при сборке (не коммитится)
```

## Примечания

- Спрайт взят с фан-вики DDLC. Персонаж Sayori и Doki Doki Literature Club
  принадлежат Team Salvato. Проект некоммерческий, фан-арт.
- Требуется X11 (Wayland-совместимость не гарантируется).

---

# Sayori Desktop Pet (English)

A BonziBuddy-style desktop pet: chibi Sayori walks around your desktop, jumps,
talks in a speech bubble and reacts to the mouse. Written in pure **C + GTK3** for Linux/X11.

## Features

- Full physics: gravity, air drag, ground friction, bounces off the floor, walls and
  ceiling of the work area, squash & stretch on impact.
- Inertia: grab and swing — Sayori flies and bounces.
- Controls:
  - **Mouse:** drag & throw; click to poke/hop; double-click for a strong toss.
  - **Keyboard:** enable "Keyboard control" in the right-click menu or tray,
    click Sayori and use `←/→` or `A/D` (walk), `↑/W/Space` (jump), `↓/S` (fast fall).
  - **Follow cursor:** toggle in menu/tray, Sayori walks toward the pointer.
- Soft shadow that shrinks and fades with altitude.
- Typewriter speech bubble with rounded corners and a tail.
- Heart particles on clicks, impacts and bounces.
- Tray icon and context menu (right click): Talk, Toss, Walk, Follow cursor,
  Keyboard control, Hide, Quit.
- Clicks pass through transparent areas (XShape); window stays on top.
- Adapts to the work area (panel/dock aware).

## Requirements

- gcc, make
- GTK3 (dev), X11, Xext
- python3 + Pillow (only to convert the sprite during build)
- A compositor (picom/compton) is recommended for smooth transparency and shadows.

Ubuntu/Debian:

```bash
sudo apt-get install build-essential libgtk-3-dev libx11-dev libxext-dev python3-pil
```

## Build & Run

```bash
make          # builds ./sayori_pet and generates build/sayori_sprite.h from assets/
./sayori_pet  # run
make run
```

The sprite is converted to a C array (`tools/sprite_to_header.py`), so no PNG/WebP
is needed at runtime and no raster image loader for gdk-pixbuf is required.

## Controls

| Action | How |
|---|---|
| Drag / throw | LMB on Sayori, move, release with speed |
| Poke / hop | LMB click |
| Strong toss | Double LMB click |
| Menu | RMB on Sayori |
| Keyboard | Enable mode, click Sayori, then arrows/WASD/Space |
| Show/hide | Click the tray icon |

## Settings

Right-click Sayori (or the tray icon) → **Settings…** opens a tabbed window where you
can tune literally everything. Buttons: **Reset** (restore defaults in the form),
**Apply** (apply and save), **Close**.

- **Physics:** gravity, air drag, friction, floor/wall/ceiling bounce, max velocities,
  jump force, inertia (throw) multiplier, drag smoothing, walk speed, poke and
  double-click forces.
- **Behavior:** idle delay (min/max), follow distance, bubble text speed, bubble hold
  time, max hearts, hearts/shadow toggles, shadow opacity, random actions.
- **Controls:** keyboard acceleration, keyboard-control and follow-cursor toggles.
- **Appearance:** Sayori scale (0.4–2.0, sprites rebuilt on the fly), "always on top".
- **Phrases:** enable toggle, a table with Add/Edit/Delete buttons and a multiline
  field (one phrase per line) with an "Apply from text" button.

Settings are stored in `~/.config/sayori-pet/settings.ini` and loaded on startup.

## Project layout

```
sayori_pet/
├── src/main.c                  # whole app (physics, rendering, UI)
├── tools/sprite_to_header.py   # sprite -> C array conversion
├── assets/sayori_chibi.png     # source sprite
├── Makefile
└── build/sayori_sprite.h       # generated at build time (not committed)
```

## Notes

- Sprite taken from the DDLC fan wiki. Sayori and Doki Doki Literature Club belong
  to Team Salvato. This is a non-commercial fan project.
- Requires X11 (Wayland compatibility is not guaranteed).