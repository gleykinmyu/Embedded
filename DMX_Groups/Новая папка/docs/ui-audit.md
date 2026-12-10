# UI audit — пересечения и пробелы (2025-12-05)

Проверка: геометрия `*.page.toml`, логика `*.nx`, `app.toml` pictures.

## Исправлено в этом проходе

| Проблема | Решение |
|----------|---------|
| **groups/channels:** полоса **bCmd** и **bPg** на одном ряду **y=552** | В edit/cmd: `matrixSetPaginationVis(0)` + показ `bCmd*`; обычный режим — наоборот |
| **settings:** `PIC_TAB_*` = 22..25 (иконки, не `tab_wide`) | 33..36 по `app.toml` |
| **catalogs:** `PIC_PAG_*` = 26..29 (`ui/tab`, не pagination) | 37..40 |
| **channels:** `tCatalog` был `text` без события | Кнопка как на groups + `on tCatalog.up` → `catalogs` |
| Комментарии page id 8/9 в nx | Согласованы с `GROUP_PAGE_ID` / `CHANNELS_PAGE_ID` |

## Пересечения (геометрия остаётся)

Скрытые (`vis 0`) кнопки касаний не получают — конфликт только когда оба слоя видимы.

| Страница | Зона | Замечание |
|----------|------|-----------|
| **groups / channels** | `bCmd*` × `bPg*` | Один ряд y=552, взаимоисключающий `vis` |
| **keybdA** | Соседние клавиши ~2px по X, стыки рядов ~2px | Нормальная сетка раскладки |
| **settings** | `tSet00..14` — три вкладки в одних координатах | По задумке; видимость через `settingsShowTab` |
| **catalogs** | `bRow6` (504..570) слегка наезжает на `bPag*` (548..) по Y | Низкий риск: пагинация по центру, строки слева; при необходимости поднять матрицу на 8–16px |

## Недоделанный / демо UI (ожидаемо до MCU)

| Место | Статус |
|-------|--------|
| `includes/events.nx` | Заглушки `printh`, TODO MCU |
| **groups/channels** | Demo-тексты («Каталог demo», счётчики ON/MIX), нет реальных данных каталога |
| **channels** | Переключение режимов через `tCtxCount` (скрытый UX для симулятора); нет отдельных кнопок режимов в ТЗ-стиле |
| **catalogs** | `bRename` / `bDelete` → `page main`; create/copy — только `selSetIndex` |
| **catalogs** | `bRow0..6` с `lockobj=1` — только программный выбор, не редактирование в редакторе |
| **main** | Иконки `pGroups`/`pChannels`/`pCatalogs` декоративные (`lockobj=1`), кликабельны большие кнопки |
| **password / msgbox / keybdA** | Контракт есть; сценарии вызова разбросаны по demo-страницам |

## Индексы картинок (`app.toml` → константы)

| Индексы | Ресурс | Использование |
|---------|--------|----------------|
| 7–10 | object normal/pressed/selected | groups, channels matrix |
| 29–30 | object empty | groups edit «+» |
| 31–32 | indicators | groups, channels |
| 33–36 | tab_wide | **settings** вкладки |
| 37–40 | pagination | groups, channels, **catalogs** (code) |

**groups/channels** в TOML для matrix: `pic = "normal"` (имена из корня pictures) — совпадает с индексами 7–8.

## Рекомендации (следующий этап)

1. Симулятор: edit-режим groups, режимы имён/состава channels — клики по нижнему ряду не должны «пробивать» на команду.
2. Подогнать layout: поднять матрицу на 20px или опустить `bCmd*` на y=548 (потребует правки TOML + пагинации).
3. Каталоги: заменить заглушки rename/delete на msgbox или keybdA по образцу channels.
4. Добавить `docs/ui-audit.md` в handoff после крупных правок layout.

Проверка: `python -m nxwright check "Новая папка"`.