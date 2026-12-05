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

Страницы (`app.toml`): main=0, **groups**=1 (матрица groups+channels, `matrixKind` на HMI), catalogs=2, settings=3, msgbox=4, keybdA=5, password=6.

## Запуск

```bash
python -m host.punr_bridge.tcp_server --port 4242
```

Подключите отладчик nxwright / Nextion **External Debugging** так, чтобы поток с панели шёл на `127.0.0.1:4242` (USART-over-TCP или виртуальный COM → TCP, зависит от вашей связки ПК↔NX1060).

На панели по умолчанию подписи и листание — **демо в `groups.nx`**. Опционально TCP-bridge может перезаписать ячейки из `punr_app.py` (release/long на матрице). Долгое нажатие в bridge: канал `on` toggle, группа `highlighted`.

Формат имён: префикс страницы + компонент, например `groups.bPg0.txt="1-30"`, `vis groups.bCmdDone,1`.

## Тест парсера

```bash
python -m unittest discover -s host/tests -q
```

## Связь с unified matrix

`host/punr_bridge/model.py` уже различает `matrix_kind` (groups vs channels) — та же ось, что планируется для одной страницы Nextion с `matrixKind.val` (см. `docs/matrix-unification.md`).