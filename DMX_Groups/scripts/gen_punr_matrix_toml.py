"""Emit PUNR matrix / pagination / indicators fragments for nxwright *.page.toml."""
from __future__ import annotations

from pathlib import Path

ORIGIN_X = 8
ORIGIN_Y = 174
STEP_X = 204
STEP_Y = 70
CARD_W = 196
CARD_H = 66
IND_SIZE = 20
IND_OFF_X = 166
IND_OFF_Y = 10

PG_Y = 122
PG_H = 44
PG_W = 96
PG_X0 = 120
PG_STEP = 100
PG_PREV_X = 8
PG_NEXT_X = 920


def matrix_buttons() -> str:
    lines: list[str] = []
    for i in range(30):
        x = ORIGIN_X + (i % 5) * STEP_X
        y = ORIGIN_Y + (i // 5) * STEP_Y
        lines.append(
            f"""[[component]]
name = "b{i}"
type = "button"
vscope = 1
x = {x}
y = {y}
w = {CARD_W}
h = {CARD_H}
sta = 2
style = 1
pic = "normal"
pic2 = "pressed"
pco = "#EEEEEE"
xcen = 0
txt = "  001\\r\\nИмя"
txt_maxl = 32

"""
        )
    return "".join(lines)


def matrix_indicators() -> str:
    lines: list[str] = []
    for i in range(30):
        x = ORIGIN_X + (i % 5) * STEP_X + IND_OFF_X
        y = ORIGIN_Y + (i // 5) * STEP_Y + IND_OFF_Y
        lines.append(
            f"""[[component]]
name = "p{i}"
type = "picture"
x = {x}
y = {y}
w = {IND_SIZE}
h = {IND_SIZE}
pic = "ui/indicators/on"

"""
        )
    return "".join(lines)


def pagination_row() -> str:
    parts = [
        f"""[[component]]
name = "bPgPrev"
type = "button"
sendkey = 1
x = {PG_PREV_X}
y = {PG_Y}
w = 96
h = {PG_H}
sta = 2
style = 1
borderc = "#1C211E"
pic = "ui/icons/left"
pic2 = "ui/icons/left"
bco = "#1C211E"
bco2 = "#38434A"
pco = "#EEEEEE"
txt = ""
txt_maxl = 0

"""
    ]
    for i in range(8):
        x = PG_X0 + i * PG_STEP
        parts.append(
            f"""[[component]]
name = "bPg{i}"
type = "button"
vscope = 1
sendkey = 1
x = {x}
y = {PG_Y}
w = {PG_W}
h = {PG_H}
sta = 2
style = 1
pic = "ui/pagination/normal"
pic2 = "ui/pagination/pressed"
bco = "#1C211E"
bco2 = "#38434A"
pco = "#EEEEEE"
txt = "1-30"
txt_maxl = 16

"""
        )
    parts.append(
        f"""[[component]]
name = "bPgNext"
type = "button"
sendkey = 1
x = {PG_NEXT_X}
y = {PG_Y}
w = 96
h = {PG_H}
sta = 2
style = 1
borderc = "#1C211E"
pic = "ui/icons/right"
pic2 = "ui/icons/right"
bco = "#1C211E"
bco2 = "#38434A"
pco = "#EEEEEE"
txt = ""
txt_maxl = 0

"""
    )
    return "".join(parts)


def punr_top_bar(active: str) -> str:
    """active: 'groups' | 'channels'."""
    tab_grp_pic = "ui/tab/active" if active == "groups" else "ui/tab/normal"
    tab_grp_pic2 = "ui/tab/active_pressed" if active == "groups" else "ui/tab/pressed"
    tab_ch_pic = "ui/tab/active" if active == "channels" else "ui/tab/normal"
    tab_ch_pic2 = "ui/tab/active_pressed" if active == "channels" else "ui/tab/pressed"
    return f"""[[component]]
name = "tTopBar"
type = "text"
x = 0
y = 0
w = 1024
h = 64
lockobj = 1
bco = "#1C211E"
txt = ""
txt_maxl = 0

[[component]]
name = "bHome"
type = "button"
sendkey = 1
x = 8
y = 6
w = 52
h = 52
sta = 2
style = 1
borderc = "#1C211E"
pic = "ui/icons/home"
pic2 = "ui/icons/home"
bco = "#1C211E"
bco2 = "#38434A"
pco = "#EEEEEE"
txt = ""
txt_maxl = 0

[[component]]
name = "bTabGroups"
type = "button"
sendkey = 1
x = 68
y = 6
w = 198
h = 52
sta = 2
style = 1
pic = "{tab_grp_pic}"
pic2 = "{tab_grp_pic2}"
bco = "#1C211E"
bco2 = "#38434A"
pco = "#EEEEEE"
ycen = 1
txt = "ГРУППЫ"
txt_maxl = 16

[[component]]
name = "bTabChannels"
type = "button"
sendkey = 1
x = 272
y = 6
w = 198
h = 52
sta = 2
style = 1
pic = "{tab_ch_pic}"
pic2 = "{tab_ch_pic2}"
bco = "#1C211E"
bco2 = "#38434A"
pco = "#EEEEEE"
ycen = 1
txt = "КАНАЛЫ"
txt_maxl = 16

[[component]]
name = "tCatalog"
type = "text"
x = 488
y = 6
w = 400
h = 52
lockobj = 1
font = "PUMS_24"
bco = "#1C211E"
pco = "#EEEEEE"
xcen = 0
ycen = 1
txt = ""
txt_maxl = 64

[[component]]
name = "bLock"
type = "button"
sendkey = 1
x = 908
y = 6
w = 52
h = 52
sta = 2
style = 1
borderc = "#1C211E"
pic = "ui/icons/lock"
pic2 = "ui/icons/unlock"
bco = "#1C211E"
bco2 = "#38434A"
txt = ""
txt_maxl = 0

[[component]]
name = "bSettings"
type = "button"
sendkey = 1
x = 960
y = 6
w = 52
h = 52
sta = 2
style = 1
borderc = "#1C211E"
pic = "ui/icons/settings"
pic2 = "ui/icons/settings"
bco = "#1C211E"
bco2 = "#38434A"
txt = ""
txt_maxl = 0

"""


def context_panel() -> str:
    return """[[component]]
name = "tCtxBar"
type = "text"
x = 8
y = 70
w = 1008
h = 52
lockobj = 1
bco = "#1C211E"
txt = ""
txt_maxl = 0

[[component]]
name = "bCtxBack"
type = "button"
sendkey = 1
x = 16
y = 76
w = 96
h = 40
style = 1
borderc = "#666666"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "НАЗАД"
txt_maxl = 12
isbr = 1

[[component]]
name = "tCtxTitle"
type = "text"
x = 120
y = 76
w = 420
h = 40
font = "PUMS_24"
bco = "#1C211E"
pco = "#EEEEEE"
ycen = 1
txt = ""
txt_maxl = 48

[[component]]
name = "tCtxCount"
type = "text"
x = 548
y = 76
w = 200
h = 40
font = "PUMS_18"
bco = "#1C211E"
pco = "#A0A4A0"
ycen = 1
txt = ""
txt_maxl = 32

"""


def cmd_button(name: str, x: int, txt: str) -> str:
    return f"""[[component]]
name = "{name}"
type = "button"
sendkey = 1
x = {x}
y = 76
w = 120
h = 40
style = 1
borderc = "#666666"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "{txt}"
txt_maxl = 16
isbr = 1

"""


def channels_cmd_panels() -> str:
    x = 760
    parts = [
        cmd_button("bCmdRename", x, "ПЕРЕИМ."),
        cmd_button("bCmdClearName", x + 128, "ОЧИСТ."),
        cmd_button("bCmdDoneNames", x + 256, "ГОТОВО"),
        cmd_button("bCmdAll", x, "ВСЕ"),
        cmd_button("bCmdSelected", x + 128, "ВЫБР."),
        cmd_button("bCmdReset", x + 256, "СБРОС"),
        cmd_button("bCmdCancel", x + 384, "ОТМЕНА"),
        cmd_button("bCmdSave", x + 512, "СОХРАН."),
    ]
    return "".join(parts)


def selection_variables() -> str:
    return """[[component]]
name = "touchTm"
type = "timer"
tim = 800
en = 0

[[component]]
name = "touchCap"
type = "touch-capture"
vscope = 1

[[component]]
name = "gTmp"
type = "variable"
vscope = 1
sta = 1
txt_maxl = 16

[[component]]
name = "chMode"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "pgAnchor"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "selIndex"
type = "variable"
vscope = 1
val = -1

[[component]]
name = "selMode"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "selCount"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "selPic0"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "selPic1"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "selPic2"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "selPic3"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "selEnMask"
type = "variable"
vscope = 1
val = -1

[[component]]
name = "selAnchor"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "multiMask"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "multiSlots"
type = "variable"
vscope = 1
val = 0

[[component]]
name = "multiAnchor"
type = "variable"
vscope = 1
val = 0

"""


def write_channels(pages_dir: Path) -> None:
    body = (
        "[page]\n"
        'name = "channels"\n'
        "type = page\n"
        "x = 0\n"
        "y = 0\n"
        "w = 1024\n"
        "h = 600\n"
        'bco = "#111511"\n\n'
        + punr_top_bar("channels")
        + context_panel()
        + channels_cmd_panels()
        + matrix_buttons()
        + matrix_indicators()
        + pagination_row()
        + selection_variables()
    )
    (pages_dir / "channels.page.toml").write_text(body, encoding="utf-8")


if __name__ == "__main__":
    raise SystemExit(
        "channels merged into groups.page.toml — use gen_punr_groups_toml.py "
        "or edit groups.page.toml directly (see docs/matrix-unification.md)."
    )