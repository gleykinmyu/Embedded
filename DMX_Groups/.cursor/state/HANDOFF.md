# Handoff — ПУНР HMI (full pass)

## Цель
ПУНР: 8 страниц, модульные includes, палитра, демо через bridge, keybdA без переименования.

## Сделано
- **8 страниц** app.toml: main, groups, channels, catalogs, settings, msgbox, keybdA, password (ids 0–7).
- **includes:** colors, selection_common, single/multi_selection, pagination, matrix, touch, events; selection.nx агрегатор.
- **groups/channels split**, matrixKind убран; host PAGE_IDS + comp_ids + matrix_sync; 16 tests OK.
- **catalogs §10**; **groups cmd** СОСТАВ, без КОПИР., sta=1, иконки.
- Палитра #121212/#1C1C1C; universal pages UI; SVG 32×32 top bar.
- Демо: `host/punr_bridge/hmi_demo.py`, нейтральный load в .nx.
- Сборка `NDCC-refactor.HMI`; previews `preview/*.png` (8 страниц load state).
- `docs/fonts-punr.md` — шрифты не заменены (PUMS).

## Компоненты [[component]]
Старт ~304 → **465** (groups 124, channels 121, catalogs 76).

## Проверки
`python -m nxwright check "Новая папка"` — 0 errors.
`python -m nxwright build "Новая папка" "NDCC-refactor.HMI" --overwrite` — OK.

## Осталось / ограничения
- Скриншоты **groups edit** / **channels multi** — только в симуляторе с переключением режима (headless = load).
- Шрифты Roboto/Plex — нужна генерация .zi вручную.
- Полный прогон сценариев §14 в GUI-симуляторе.
- После смены layout: nxwright dump → comp_ids.