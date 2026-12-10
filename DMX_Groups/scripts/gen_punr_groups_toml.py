"""Emit pages/groups.page.toml and pages/channels.page.toml (PUNR matrix §9)."""
from __future__ import annotations

from pathlib import Path

MATRIX_COLS = 5
MATRIX_ROWS = 6
ORIGIN_X = 8
ORIGIN_Y = 128
STEP_X = 204
STEP_Y = 70
CARD_W = 196
CARD_H = 66

PAGE_BCO = "#121212"
NAV_BCO = "#1C1C1C"


def page_header(name: str) -> str:
    return f"""[page]
name = "{name}"
type = "page"
x = 0
y = 0
w = 1024
h = 600
bco = "{PAGE_BCO}"


"""


def top_bar(active: str) -> str:
    grp_tab = "active" if active == "groups" else "normal"
    grp_tab2 = "active_pressed" if active == "groups" else "pressed"
    ch_tab = "active" if active == "channels" else "normal"
    ch_tab2 = "active_pressed" if active == "channels" else "pressed"
    return f"""
[[component]]
name = "tTopBar"
type = "text"
x = 0
y = 0
w = 1024
h = 64
lockobj = 1
bco = "{NAV_BCO}"
txt = ""
txt_maxl = 0

[[component]]
name = "bHome"
type = "button"
x = 8
y = 6
w = 52
h = 52
lockobj = 1
sta = 2
style = 1
borderc = "{NAV_BCO}"
pic = "ui/icons/home"
pic2 = "ui/icons/home"
bco = "{NAV_BCO}"
bco2 = "#38434A"
txt = ""
txt_maxl = 0

[[component]]
name = "bNavGrp"
type = "button"
x = 68
y = 6
w = 198
h = 52
lockobj = 1
sta = 2
style = 1
borderc = "{NAV_BCO}"
font = "PUMS_24"
pic = "ui/tab/{grp_tab}"
pic2 = "ui/tab/{grp_tab2}"
bco = "{NAV_BCO}"
bco2 = "#38434A"
pco = "#EEEEEE"
txt = "ГРУППЫ"
txt_maxl = 16
isbr = 1

[[component]]
name = "bNavCh"
type = "button"
x = 270
y = 6
w = 198
h = 52
lockobj = 1
sta = 2
style = 1
borderc = "{NAV_BCO}"
font = "PUMS_24"
pic = "ui/tab/{ch_tab}"
pic2 = "ui/tab/{ch_tab2}"
bco = "{NAV_BCO}"
bco2 = "#38434A"
pco = "#EEEEEE"
txt = "КАНАЛЫ"
txt_maxl = 16
isbr = 1

[[component]]
name = "tCatalog"
type = "button"
x = 480
y = 6
w = 416
h = 52
lockobj = 1
font = "PUMS_24"
style = 1
borderc = "{NAV_BCO}"
bco = "{NAV_BCO}"
bco2 = "{NAV_BCO}"
pco = "#EEEEEE"
xcen = 0
ycen = 1
txt = ""
txt_maxl = 64

[[component]]
name = "bLock"
type = "button"
x = 908
y = 6
w = 52
h = 52
sta = 2
style = 1
borderc = "{NAV_BCO}"
pic = "ui/icons/lock"
pic2 = "ui/icons/unlock"
bco = "{NAV_BCO}"
bco2 = "#38434A"
txt = ""
txt_maxl = 0

[[component]]
name = "bSettings"
type = "button"
x = 960
y = 6
w = 52
h = 52
sta = 2
style = 1
borderc = "{NAV_BCO}"
pic = "ui/icons/settings"
pic2 = "ui/icons/settings"
bco = "{NAV_BCO}"
bco2 = "#38434A"
txt = ""
txt_maxl = 0

"""


def groups_context() -> str:
    return """
[[component]]
name = "tCtxBar"
type = "text"
x = 0
y = 70
w = 1024
h = 52
lockobj = 1
bco = "#1C1C1C"
txt = ""
txt_maxl = 0

[[component]]
name = "tCountOn"
type = "text"
x = 16
y = 76
w = 200
h = 40
font = "PUMS_18"
bco = "#1C1C1C"
pco = "#EEEEEE"
ycen = 1
txt = "ON: 0"
txt_maxl = 24

[[component]]
name = "tCountMixed"
type = "text"
x = 224
y = 76
w = 200
h = 40
font = "PUMS_18"
bco = "#1C1C1C"
pco = "#EEEEEE"
ycen = 1
txt = "MIX: 0"
txt_maxl = 24

[[component]]
name = "tCountSel"
type = "text"
x = 432
y = 76
w = 200
h = 40
font = "PUMS_18"
bco = "#1C1C1C"
pco = "#EEEEEE"
ycen = 1
txt = "SEL: 0"
txt_maxl = 24

[[component]]
name = "bEditMode"
type = "button"
x = 840
y = 74
w = 168
h = 44
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "РЕДАКТ."
txt_maxl = 16
isbr = 1

"""


def channels_context() -> str:
    return """
[[component]]
name = "tCtxBar"
type = "text"
x = 0
y = 70
w = 1024
h = 52
lockobj = 1
bco = "#1C1C1C"
txt = ""
txt_maxl = 0

[[component]]
name = "tCtxTitle"
type = "text"
x = 16
y = 76
w = 320
h = 40
font = "PUMS_18"
bco = "#1C1C1C"
pco = "#EEEEEE"
ycen = 1
txt = "Все каналы"
txt_maxl = 32

[[component]]
name = "tCtxCount"
type = "text"
x = 344
y = 76
w = 280
h = 40
font = "PUMS_18"
bco = "#1C1C1C"
pco = "#EEEEEE"
ycen = 1
txt = "CH: 30"
txt_maxl = 32

[[component]]
name = "bCtxBack"
type = "button"
x = 840
y = 74
w = 168
h = 44
sta = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "НАЗАД"
txt_maxl = 16
isbr = 1

"""


def matrix_buttons() -> str:
    lines: list[str] = []
    for i in range(30):
        col = i % MATRIX_COLS
        row = i // MATRIX_COLS
        x = ORIGIN_X + col * STEP_X
        y = ORIGIN_Y + row * STEP_Y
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
borderc = "#666666"
font = "PUMS_18"
pic = "ui/object/normal"
pic2 = "ui/object/pressed"
bco = "#292929"
bco2 = "#53636D"
pco = "#EEEEEE"
xcen = 0
txt = "  001\\r\\n  "
txt_maxl = 32

"""
        )
    return "".join(lines)


def matrix_indicators() -> str:
    lines: list[str] = []
    for i in range(30):
        col = i % MATRIX_COLS
        row = i // MATRIX_COLS
        x = ORIGIN_X + col * STEP_X + CARD_W - 24
        y = ORIGIN_Y + row * STEP_Y + 8
        lines.append(
            f"""[[component]]
name = "p{i}"
type = "picture"
x = {x}
y = {y}
w = 20
h = 20
pic = "ui/indicators/on"

"""
        )
    return "".join(lines)


def groups_cmd_panel() -> str:
    cmds = (
        ("bCmdCreate", 8, "СОЗДАТЬ", "ui/icons/add"),
        ("bCmdRename", 212, "ИМЯ", "ui/icons/edit"),
        ("bCmdMembers", 416, "СОСТАВ", "ui/icons/members"),
        ("bCmdDelete", 620, "УДАЛИТЬ", "ui/icons/delete"),
        ("bCmdDone", 824, "ГОТОВО", "ui/icons/done"),
    )
    lines: list[str] = []
    for name, x, label, icon in cmds:
        lines.append(
            f"""[[component]]
name = "{name}"
type = "button"
vscope = 1
x = {x}
y = 552
w = 196
h = 44
sta = 1
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "{label}"
txt_maxl = 16
isbr = 1

[[component]]
name = "p{name[1:]}"
type = "picture"
x = {x + 8}
y = 562
w = 24
h = 24
lockobj = 1
pic = "{icon}"

"""
        )
    return "".join(lines)


def channels_cmd_panel() -> str:
    specs = (
        ("bCmdRename", 168, 152, "ПЕРЕИМ.", 0),
        ("bCmdClearName", 328, 152, "ОЧИСТ.", 0),
        ("bCmdDoneNames", 488, 152, "ГОТОВО", 0),
        ("bCmdAll", 8, 120, "ВСЕ", 0),
        ("bCmdSelected", 136, 120, "ВЫБР.", 0),
        ("bCmdReset", 264, 120, "СБРОС", 0),
        ("bCmdCancel", 392, 120, "ОТМЕНА", 0),
        ("bCmdSave", 520, 140, "СОХР.", 0),
    )
    lines: list[str] = []
    for name, x, w, label, _ in specs:
        lines.append(
            f"""[[component]]
name = "{name}"
type = "button"
vscope = 1
x = {x}
y = 552
w = {w}
h = 44
sta = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "{label}"
txt_maxl = 16
isbr = 1

"""
        )
    return "".join(lines)


def pagination() -> str:
    lines: list[str] = [
        """[[component]]
name = "bPgPrev"
type = "button"
x = 16
y = 552
w = 52
h = 44
sta = 2
style = 1
borderc = "#53636D"
pic = "ui/icons/left"
pic2 = "ui/icons/left"
bco = "#38434A"
bco2 = "#53636D"
txt = ""
txt_maxl = 0

"""
    ]
    start_x = 80
    for i in range(8):
        x = start_x + i * 100
        lines.append(
            f"""[[component]]
name = "bPg{i}"
type = "button"
vscope = 1
x = {x}
y = 552
w = 96
h = 44
sta = 2
style = 1
borderc = "#666666"
font = "PUMS_18"
pic = "ui/pagination/normal"
pic2 = "ui/pagination/pressed"
bco = "#292929"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = ""
txt_maxl = 8

"""
        )
    lines.append(
        """[[component]]
name = "bPgNext"
type = "button"
x = 956
y = 552
w = 52
h = 44
sta = 2
style = 1
borderc = "#53636D"
pic = "ui/icons/right"
pic2 = "ui/icons/right"
bco = "#38434A"
bco2 = "#53636D"
txt = ""
txt_maxl = 0

"""
    )
    return "".join(lines)


def selection_vars_groups() -> str:
    init_vals = {"selIndex": -1, "sel2Index": -1}
    names = (
        "selIndex",
        "selMode",
        "selCount",
        "selPic0",
        "selPic1",
        "selPic2",
        "selPic3",
        "selEnMask",
        "selAnchor",
        "sel2Index",
        "sel2Mode",
        "sel2Count",
        "sel2Pic0",
        "sel2Pic1",
        "sel2Pic2",
        "sel2Pic3",
        "sel2EnMask",
        "sel2Anchor",
        "pagSlotCount",
        "editMode",
        "multiMask",
        "multiSlots",
        "multiMode",
        "multiPic0",
        "multiPic1",
        "multiPic2",
        "multiPic3",
        "multiEnMask",
        "multiAnchor",
        "gTmp",
    )
    return _vars_block(names, init_vals, pag_default=8)


def selection_vars_channels() -> str:
    init_vals = {"selIndex": -1, "sel2Index": -1}
    names = (
        "selIndex",
        "selMode",
        "selCount",
        "selPic0",
        "selPic1",
        "selPic2",
        "selPic3",
        "selEnMask",
        "selAnchor",
        "sel2Index",
        "sel2Mode",
        "sel2Count",
        "sel2Pic0",
        "sel2Pic1",
        "sel2Pic2",
        "sel2Pic3",
        "sel2EnMask",
        "sel2Anchor",
        "pagSlotCount",
        "chMode",
        "multiMask",
        "multiSlots",
        "multiMode",
        "multiPic0",
        "multiPic1",
        "multiPic2",
        "multiPic3",
        "multiEnMask",
        "multiAnchor",
        "gTmp",
    )
    return _vars_block(names, init_vals, pag_default=8)


def _vars_block(names: tuple[str, ...], init_vals: dict[str, int], pag_default: int) -> str:
    lines: list[str] = []
    for name in names:
        if name == "gTmp":
            lines.append(
                """[[component]]
name = "gTmp"
type = "variable"
vscope = 1
sta = 1
txt_maxl = 16

"""
            )
            continue
        val = init_vals.get(name, pag_default if name == "pagSlotCount" else 0)
        lines.append(
            f"""[[component]]
name = "{name}"
type = "variable"
vscope = 1
val = {val}

"""
        )
    lines.append(
        """[[component]]
name = "touchTm"
type = "timer"
vscope = 1
tim = 800
en = 0

[[component]]
name = "touchCap"
type = "touch-capture"
vscope = 1

"""
    )
    return "".join(lines)


def build_groups_toml() -> str:
    return (
        page_header("groups")
        + top_bar("groups")
        + groups_context()
        + matrix_buttons()
        + matrix_indicators()
        + groups_cmd_panel()
        + pagination()
        + selection_vars_groups()
    )


def build_channels_toml() -> str:
    return (
        page_header("channels")
        + top_bar("channels")
        + channels_context()
        + matrix_buttons()
        + matrix_indicators()
        + channels_cmd_panel()
        + pagination()
        + selection_vars_channels()
    )


def write_outputs(pages_dir: Path) -> None:
    pages_dir.mkdir(parents=True, exist_ok=True)
    (pages_dir / "groups.page.toml").write_text(build_groups_toml(), encoding="utf-8")
    (pages_dir / "channels.page.toml").write_text(build_channels_toml(), encoding="utf-8")


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1]
    pages = root / "Новая папка" / "pages"
    write_outputs(pages)
    print("wrote groups.page.toml and channels.page.toml")