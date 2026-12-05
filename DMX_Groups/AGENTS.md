# DMX_Groups — контекст для агента

Проект **Nextion Editor** (HMI) ПУНР: DMX-группы и каналы, 8 физических страниц (`app.toml`).

## Структура

| Путь | Назначение |
|------|------------|
| `Новая папка/` | Рабочий проект: `app.toml`, `defaults.toml`, `program.nx` |
| `Новая папка/pages/` | `*.page.toml` (разметка), `*.nx` (события) |
| `Новая папка/includes/` | Общая nx-библиотека (см. ниже) |
| `Новая папка/pictures/`, `fonts/` | Ресурсы |
| `host/` | Python TCP bridge (`punr_bridge`) — эмуляция МК |
| `scripts/` | Генераторы TOML (`gen_punr_groups_toml.py` и др.) |
| `NDCC-refactor.HMI` | Артефакт сборки nxwright (актуальный) |
| `NDCC.HMI`, `NDCC (2).HMI` | Старые экспорты / архив |

## Страницы (`app.toml` → `pages/`)

| Имя | Файлы |
|-----|--------|
| `main` | `main.page.toml`, `main.nx` |
| `groups` | `groups.page.toml`, `groups.nx` |
| `channels` | `channels.page.toml`, `channels.nx` |
| `catalogs` | `catalogs.page.toml`, `catalogs.nx` |
| `settings` | `settings.page.toml`, `settings.nx` |
| `msgbox` | `msgbox.page.toml`, `msgbox.nx` |
| `keybdA` | `keybdA.page.toml`, `keybdA.nx` |
| `password` | `password.page.toml`, `password.nx` |

Матрица 5×6 — отдельные страницы **groups** и **channels** (не одна merged-страница).

## Includes (`Новая папка/includes/`)

| Файл | Назначение |
|------|------------|
| `events.nx` | Отправка кадров на UART (Touch / Selection / MsgBox / Keyboard / Password) |
| `touch.nx` | TouchEvent, long press (`tc=2`) |
| `selection.nx` | Агрегатор выбора |
| `selection_common.nx` | Общие хелперы sel2 |
| `single_selection.nx` | Одиночный выбор |
| `multi_selection.nx` | Множественный выбор |
| `matrix.nx` | Ячейки матрицы |
| `pagination.nx` | Пагинация `bPg0..7`, prev/next |
| `colors.nx` | Палитра / цвета UI |

## Проверки (nxwright)

```bash
python -m nxwright check "Новая папка"
python -m nxwright build "Новая папка" "NDCC-refactor.HMI" --overwrite
```

Прошивка на панель — **Nextion Editor** (GUI). Критерий для `.nx`: согласованность с `*.page.toml`, `check` без ошибок.

Host (без железа):

```bash
python -m unittest discover -s host/tests -q
python -m host.punr_bridge.tcp_server --port 4242
```

## Cursor: оркестратор

Субагенты и правило — `.cursor/agents/`, `.cursor/rules/orchestrator.mdc`. Источник: [tools](https://github.com/gleykinmyu/tools) (`cursor/`).

Handoff: `.cursor/state/HANDOFF.md`.