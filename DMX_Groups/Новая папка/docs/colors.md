# Palette and runtime color constants

## Source of truth (hex)

`palette.toml` — defines for **`.page.toml`** (`#rrggbb`, `var(--NAME)` in styles).

`includes/colors.nx` — те же имена для **кода** (`.nx`): меняете hex в `palette.toml` и пересчитываете decimal в `colors.nx`, либо переопределяете константы в `colors.nx` только для runtime (документируйте отличие).

## Правило

- В `.nx` не использовать «голые» числа для цветов и индексов картинок там, где есть имя в палитре или в таблице ниже.
- Исключение: координаты, таймеры, счётчики — не цвета.
- Подключение: `include "../includes/colors.nx" partial` (или без partial, если include не тянет лишних компонентов).

## `includes/colors.nx` (runtime)

| Имя | Hex | Тип | Назначение |
|-----|-----|-----|------------|
| `CLR_PAGE` | #121212 | 24-bit | фон страницы |
| `CLR_OBJECT` | #292929 | 24-bit | карточка / строка |
| `CLR_BORDER` | #666666 | 24-bit | обводка (если атрибут 24-bit) |
| `CLR_NAV` | #1C1C1C | 24-bit | навигация |
| `CLR_ACTION` | #38434A | 24-bit | командная кнопка |
| `CLR_PRESSED` | #53636D | 24-bit | нажатие |
| `CLR_SELECTED` | #A96B23 | 24-bit | выделение заливка |
| `CLR_ACCENT` | #FFA629 | 24-bit | акцент |
| `CLR_ON` | #00EF39 | 24-bit | включено |
| `CLR_MIXED` | #FFB52C | 24-bit | частично |
| `CLR_DANGER` | #513333 | 24-bit | опасное действие |
| `CLR_DANGER_PRESSED` | #704444 | 24-bit | опасное нажатие |
| `CLR_TEXT` | #EEEEEE | 24-bit | основной текст |
| `CLR_DISABLED` | #232823 | 24-bit | недоступно |
| `CLR_SELECTED_PRESSED` | #BD833D | 24-bit | выделение + press |
| `CLR_ERROR` | #FF5555 | 24-bit | ошибка |
| `CLR565_BORDER` | #666666 | RGB565 | `borderc` обычная |
| `CLR565_ACCENT` | #FFA629 | RGB565 | `borderc` выделение |
| `CLR565_OBJECT` | #292929 | RGB565 | multi demo normal |
| `CLR565_SELECTED` | #A96B23 | RGB565 | multi selected |
| `CLR565_SELECTED_PRESSED` | #BD833D | RGB565 | multi sel pressed |
| `CLR565_PRESSED` | #53636D | RGB565 | multi pressed |

Пересчёт из hex (Python):

```python
int("#38434A"[1:], 16)  # CLR_* 24-bit
# RGB565: ((r&0xF8)<<8)|((g&0xFC)<<3)|(b>>3)
```

## Другие константы (не цвета)

| Где | Имя | Смысл |
|-----|-----|--------|
| `includes/touch.nx` | `TOUCH_*` (page-local) | 4-й байт NIS 0x65; `touchHold`… — строка в шапке для `program.nx` |
| `includes/selection_common.nx` | `SEL_BORDER`, `SEL_PIC`, `SEL_UNDERLINE` | режим выделения |
| `pages/msgbox.nx` | `MSGBOX_PIC_*` | индекс картинки в `app.toml` → пересчитывать при смене порядка `pictures` |
| Страницы | `MECH_PAGE_ID`, `PIC_OBJ_*` | id страницы / pic по текущему `app.toml` |

При смене порядка `pictures` в `app.toml` обновите page-local `MSGBOX_PIC_*` / `PIC_*` и эту таблицу.