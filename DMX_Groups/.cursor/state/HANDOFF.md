# Handoff — ПУНР HMI

## Цель
8 страниц ПУНР, демо без MCU; keybdA — штатное имя Nextion.

## Страницы (app.toml)
main, groups, channels, catalogs, settings, msgbox, keybdA, password

## Сделано
- Удалены: mGroup, mFile, browser, wait, grpEdit, chSel, keybdB, mech.
- `group` → **groups**, ids: groups=1, channels=2.
- Includes + docs/colors.md, hmi-universal-pages.md.

## Проверки
`python -m nxwright check "Новая папка"` — 0 errors.

## Следующее
- Симулятор, выравнивание PIC_* в .nx с app.toml.
- Рефактор генераторов/scripts при необходимости.