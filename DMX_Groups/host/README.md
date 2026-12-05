# PUNR host bridge (Python → TCP)

Эмулятор логики МК на ПК: принимает те же байты, что HMI шлёт в UART (`printh` / `prints` из `includes/events.nx` и `includes/touch.nx`).

## Протокол (HMI → host)

| Байт 0 | Смысл | Дальше |
|--------|--------|--------|
| `0x65` | Touch (NIS + long) | `pageId`, `compId`, `event`, затем `FF FF FF` |
| `0x7B` | Selection | `mask` (1 или 4 байта LE), `FF FF FF` |
| `0x7C` | MsgBox | `reqId`, `button`, `FF FF FF` |
| `0x7D` | Keyboard | `reqId`, `result`, `FF FF FF`, затем строка `prints` + `0x00` |
| `0x7E` | Password | как keyboard |

### Индексы страниц (`app.toml` → UART `pageId`)

| page id | Страница | Matrix / примечание |
|--------:|----------|---------------------|
| 0 | `main` | — |
| 1 | `groups` | матрица 5×6, пагинация |
| 2 | `channels` | матрица 5×6, `chMode` |
| 3 | `catalogs` | — |
| 4 | `settings` | — |
| 5 | `msgbox` | — |
| 6 | `keybdA` | — |
| 7 | `password` | — |

Константы: `host/punr_bridge/punr_app.py` (`PAGE_*`).

## Запуск

```bash
python -m host.punr_bridge.tcp_server --port 4242
```

Подключите отладчик nxwright / Nextion **External Debugging** так, чтобы поток с панели шёл на `127.0.0.1:4242` (USART-over-TCP или виртуальный COM → TCP, зависит от вашей связки ПК↔NX1060).

Без bridge панель грузится с **пустыми** подписями в `groups.nx` / `catalogs.nx` / `settings.nx`. При подключении TCP-bridge шлёт демо из `host/punr_bridge/hmi_demo.py` и `demo_catalogs.py` (`apply_demo_hmi_state()`), затем синхронизирует матрицу из `punr_app.py` (release/long на матрице). Долгое нажатие: канал `on` toggle, группа `highlighted`.

Формат имён: префикс страницы + компонент, например `groups.bPg0.txt="1-30"`, `vis groups.bCmdDone,1`.

## Тест парсера

```bash
python -m unittest discover -s host/tests -q
```

## Две matrix-страницы

`matrix_kind` выставляется по `page_id` touch (1 → groups, 2 → channels). `matrix_sync` шлёт команды с префиксом `groups.*` или `channels.*`. Id компонентов — `host/punr_bridge/comp_ids.py` (dump nxwright).