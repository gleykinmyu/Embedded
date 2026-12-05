# Groups + Channels — две matrix-страницы (ПУНР §9)

> **Устарело:** идея **одной** matrix-страницы с переключением через `matrixKind` и генератор `scripts/gen_punr_matrix_toml.py` (merged `groups`+`channels`). В репозитории split выполнен; `matrixKind` в `program.nx` удалён. Для разметки матрицы использовать **`scripts/gen_punr_groups_toml.py`** → `groups.page.toml` + `channels.page.toml`.

ПУНР §9 — отдельные физические страницы `groups` и `channels` с общей сеткой 5×6 (ТЗ §7.2/7.3 допускает 4 режима каналов на той же геометрии).

## Статус

- **8 страниц** в `app.toml`: `main`, `groups`, `channels`, `catalogs`, `settings`, `msgbox`, `keybdA`, `password`.
- Общие includes: `includes/matrix.nx`, `includes/pagination.nx`.
- Host: `PAGE_GROUPS=1`, `PAGE_CHANNELS=2`; `matrix_sync` префикс `groups.*` / `channels.*` по `matrix_kind`.

## Геометрия (общая)

| Параметр | Значение |
|----------|----------|
| Сетка | 5×6 (30 ячеек) |
| Origin | 8, 128 |
| Шаг | 204 × 70 |
| Нижний ряд (пагинация / команды) | Y = 552 |

## Навигация

| Вкладка | Действие |
|---------|----------|
| `bNavGrp` | `page groups` |
| `bNavCh` | `page channels` |
| `main` | `bGroups` → groups, `bChannels` → channels |