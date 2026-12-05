# Universal HMI overlays (stage 3 contract)

Проект: **7 физических страниц** в `app.toml` — `main`, `groups` (матрица групп и каналов, `matrixKind`), `catalogs`, `settings`, `msgbox`, **keybdA**, `password`.

Универсальные overlay: **keybdA**, **password**, **msgbox**. MCU: touch — `includes/touch.nx`; прочие события — `includes/events.nx`.

**Host (Python, TCP):** эмулятор протокола на ПК — [`host/README.md`](../../host/README.md). Groups/channels → одна matrix: [`docs/matrix-unification.md`](../../docs/matrix-unification.md).

| id | page |
|----|------|
| 0 | main |
| 1 | groups |
| 2 | catalogs |
| 3 | settings |
| 4 | msgbox |
| 5 | keybdA |
| 6 | password |

## Serial events (HMI → MCU)

| Tag  | Function               | Payload |
|------|------------------------|---------|
| 0x65 | `sendTouchExtended`    | NIS touch return, 7 bytes: `0x65 pageId compId event 0xFF 0xFF 0xFF` — event: 0 release, 1 press (as Send Component ID), **2 long** (HMI extension) |
| 0x7B | `sendSelectionEvent`   | `mask` — multi-select bitmask |
| 0x7C | `sendMsgBoxEvent`      | `requestId, buttonIndex` (0..2) |
| 0x7D | `sendKeyboardEvent`    | `requestId, result` (0 cancel, 1 OK) then `prints` text |
| 0x7E | `sendPasswordEvent`    | `requestId, result` (0 cancel, 1 OK) then `prints` password |

Page id for touch uses runtime **`dp`** (current page), not a stored variable.

## MsgBox (`page msgbox`)

**Before** `page msgbox`, caller sets page-local variables (`vscope=1`):

- `msgReqId` — correlates with MCU handler
- `msgTitle`, `msgBody` — text
- `msgIconType` — 0 info, 1 question, 2 warning, 3 error
- `msgBtnCount` — 1..3
- `msgBtn0`..`msgBtn2` — button captions
- `msgDanger0`..`msgDanger2` — non-zero → danger styling
- `msgReturnPage` — page id after close

On button tap: `sendMsgBoxEvent(msgReqId, index)` then `page msgReturnPage`. See `pages/msgbox.nx`.

## Keyboard (`keybdA`)

**Before** `page keybdA`, caller sets on the keyboard page (`vscope=1` where noted):

- `loadpageid` — caller page index (legacy field write target)
- `loadcmpid` — caller component id (text/number field)
- `kbReqId` — correlates with MCU `sendKeyboardEvent`
- `kbReturnPage` — page id after close; if `0`, defaults to `loadpageid` on load

Keyboard still reads/writes `p[loadpageid].b[loadcmpid]` by component type on **OK** (legacy). Serial:

- **Cancel** (`b251`): `sendKeyboardEvent(kbReqId, 0, "")` then `page kbReturnPage`
- **OK** (`b210`): `sendKeyboardEvent(kbReqId, 1, input.txt)` then legacy write + `page kbReturnPage`

Имя **keybdA** не переименовывать (`system_page = "keyboard"`).

## Password (`page password`)

Numeric entry only (4–8 digits by default, configurable). **Before** `page password`, caller sets (`vscope=1`):

- `pwdReqId` — MCU correlation id
- `pwdMinLen`, `pwdMaxLen` — inclusive length check on OK (buffer max 8)
- `pwdReturnPage` — page id after close
- `pwdTitle` — shown in `tTitle` (empty → `"Password"`)

UI: mask via `tDisp.pw`, show/hide (`bEye`), backspace, clear, Cancel, OK. On exit the buffer is wiped.

- **Cancel**: `sendPasswordEvent(pwdReqId, 0, "")`
- **OK** (valid length): `sendPasswordEvent(pwdReqId, 1, pwdBuf)`

See `pages/password.nx`.

## Coding (nxlang)

- Адресация `p[]` / `b[]`, `vis` по id: [nxlang-addressing.md](nxlang-addressing.md).
- Функцию в `includes/` или на странице выделяем только при **двух и более** вызовах или публичном API библиотеки.
- Один вызов — тело сразу в `on …:` / в единственном месте вызова.
- `send*` в `events.nx` — тонкие заглушки протокола, не дублировать.
- **Цвета и общие величины — только константы:** `includes/colors.nx`, `SEL_*`, page-local `MSGBOX_PIC_*`; `TOUCH_*` только в `touch.nx`. Без «магических» decimal в коде. Каталог: [colors.md](colors.md); hex в `palette.toml`, runtime decimal в `colors.nx` (можно переопределить в проекте).

## Touch long-press (`includes/touch.nx`)

Touch globals: copy the first line of **`includes/touch.nx`** into **`program.nx`** (`int touchHold,touchBtn,touchLongDone`). `includes/touch.nx`: `TOUCH_*`, TouchCap, `sendTouchExtended` (event `0` = release for cmd buttons).

Matrix pages: **`touchTm`** + **`touchCap`**. On load: `touchClearState()`. `selAnchor` / `selCount` on down only.

`includes/touch.nx` (partial include) wires `on touchCap.down` / `up` and `on touchTm.timer` — press/release/long for the matrix only. Page implements **`touchAfterRelease(compId)`** for local UI (selection / multi) on short release. No per-cell `on bN.down` / `up` for MCU. Nav and command buttons keep their own events.