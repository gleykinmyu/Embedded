# Groups + Channels = одна matrix-страница

Исходный ТЗ §7.3: **одна физическая страница** для режимов CH_ALL / CH_GROUP / CH_EDIT_*; §7.2 и §7.3 — **одна геометрия** матрицы. Сверка: [PUNR-TZ-alignment.md](PUNR-TZ-alignment.md).

## Статус (сделано)

- **7 страниц** в `app.toml`; матрица только **`groups`** (id 1). `channels.page.toml` / `channels.nx` удалены.
- `program.nx` → **`matrixKind`**; `main` и вкладки `bNavGrp`/`bNavCh` переключают kind без смены страницы.
- Union компонентов и логики в `groups.page.toml` + `groups.nx` (`matrixRefresh`, `chMode`, edit groups).
- Host: `PAGE_MATRIX=1`, префикс HMI `groups.*`; `matrix_kind` по touch `bNavGrp`/`bNavCh` (`comp_ids.py`).

## Целевая архитектура

| Слой | Решение |
|------|---------|
| Nextion | **Одна** страница `matrix` (или оставить имя `groups`, убрать `channels` из `app.toml`) |
| Переменная | `matrixKind.val`: `0` = группы, `1` = каналы |
| Режим | `matrixMode.val`: объединяет `editMode` + `chMode` (таблица режимов в `.nx`) |
| Подписи | `matrixApplyLabels()` — nav tabs, ctx-строка, шаблон ячейки (`grp` / `CH` + имя) |
| Навигация | `bNavGrp` / `bNavCh` **не** `page`, а `matrixKind=0/1` + refresh |
| Генерация | Один `scripts/gen_matrix_page.py` → один `.page.toml` (union всех `bCmd*`) |
| Логика nx | `includes/matrix_page.nx` + тонкий `pages/matrix.nx` (события) |
| Host/MCU | Один `PunrModel.matrix_kind` (`host/punr_bridge/model.py`) |

## Дальше

1. Вынести общую матрицу в `includes/matrix_page.nx` (по желанию).
2. Один генератор `gen_matrix_page.py` вместо `gen_punr_groups_toml` / legacy `gen_punr_matrix_toml`.
3. Симулятор + TCP: все режимы §7.2–7.3; расширить `matrix_sync` до 30 ячеек.