# ПУНР — сверка с исходным ТЗ (промпт)

Источник: первое сообщение сессии «ПУНР — разработка HMI…». Матрица **сделано / частично / следующий шаг** (по коду и `app.toml`).

## Архитектура

| ТЗ | Сейчас | Статус | Действие |
|----|--------|--------|----------|
| HMI визуал в Nextion, прикладная логика на MCU | Демо в `.nx`, UART; **`host/punr_bridge`** | частично | Довести до полного сценария §7 на bridge, затем МК |
| 8 физических страниц §7 | 8 в `app.toml` | **готово** | — |
| **§7.3: 4 режима channels** | `channels.nx`, `chMode` 0..3; host `ChannelMode` в `punr_app.py` | частично | Синхрон `chMode` и команд channels с host; прогон в nxwright |
| Groups и channels — одна геометрия 5×6 §7.2/7.3 | `groups.page.toml`, `channels.page.toml`, `gen_punr_groups_toml.py` | **готово** | — |
| Пагинация: текст диапазонов **MCU**, подсветка Nextion §5.4 | `matrix_sync` → `bPg*.txt`, ячейки/индикаторы; автономно — демо в `.nx` | частично | Команды edit/cmd, catalogs; убрать дубли demo там, где ведёт host |
| Пагинация **y=552** в ТЗ §7.2 | **y=552**; **bCmd** на том же ряду (edit) | **готово** | — |
| Режим редактирования groups: СОЗДАТЬ/ИМЯ/СОСТАВ/УДАЛ/ГОТОВО | `bCmd*`, `grpRefreshCmdAvailability` в HMI | частично | Обработка `bCmd*` в `punr_app` + ответы `vis`/`sta` |
| Контекст: счётчики groups / имя группы channels | `tCount*` / `tCtx*`; демо в `hmi_demo.py` при TCP connect | частично | Живые строки из модели при touch/pagination |

## События §9.1

| Событие | HMI | Host | Статус |
|---------|-----|------|--------|
| TouchEvent + long `tc=2` | `0x65` в `touch.nx` | `PunrApplication.on_touch` | **готово** (matrix + пагинация) |
| SelectionEvent | `0x7B` | `on_selection` | **готово** (mask в модели) |
| MsgBox / Keyboard / Password | `0x7C–0x7E` | `handler` — лог | частично | Полные сценарии §10–12 |

Отдельных PaginationEvent / SingleSelectionEvent **нет** — по ТЗ.

## Python bridge (§11.5)

| Шаг | Статус |
|-----|--------|
| 1. TCP-сервер (`host/punr_bridge/tcp_server.py`, `host/README.md`) | **готово** |
| 2. `punr_app.py` — каталог, группы, каналы, пагинация, `matrix_kind` | **готово** (базовая модель) |
| 3. Ответы на панель (`hmi_commands` → serial); refresh после touch на matrix | **готово** (`matrix_sync`, `apply_demo_hmi_state`) |
| 4. `comp_ids.py` ↔ кнопки (dump `NDCC-refactor.HMI`, split pages) | **готово** |

## Параллельные потоки

- **A.** Слияние matrix — **отменено**; split **`channels`** выполнен (см. `docs/matrix-unification.md`).
- **B.** Рост `host/punr_bridge` до полного прогона сценариев §7.2–7.5 без железа — в работе.