"""Emit pages/group.page.toml for PUNR groups UI (matrix 5x6, pagination, top bar)."""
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

PAGE_HEADER = """[page]
name = "group"
type = "page"
x = 0
y = 0
w = 1024
h = 600
bco = "#111511"

"""

TOP_BAR = """
[[component]]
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
x = 8
y = 6
w = 52
h = 52
lockobj = 1
sta = 2
style = 1
borderc = "#1C211E"
pic = "ui/icons/home"
pic2 = "ui/icons/home"
bco = "#1C211E"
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
borderc = "#1C211E"
font = "PUMS_24"
pic = "ui/tab/active"
pic2 = "ui/tab/active_pressed"
bco = "#1C211E"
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
borderc = "#1C211E"
font = "PUMS_24"
pic = "ui/tab/normal"
pic2 = "ui/tab/pressed"
bco = "#1C211E"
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
borderc = "#1C211E"
bco = "#1C211E"
bco2 = "#1C211E"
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

CONTEXT = """
[[component]]
name = "tCtxBar"
type = "text"
x = 0
y = 70
w = 1024
h = 52
lockobj = 1
bco = "#1C211E"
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
bco = "#1C211E"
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
bco = "#1C211E"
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
bco = "#1C211E"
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
pic = "normal"
pic2 = "pressed"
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


def cmd_panel() -> str:
  names = (
      ("bCmdCreate", 8, "СОЗДАТЬ"),
      ("bCmdRename", 168, "ИМЯ"),
      ("bCmdDelete", 328, "УДАЛ."),
      ("bCmdCopy", 488, "КОПИР."),
      ("bCmdDone", 808, "ГОТОВО"),
  )
  lines: list[str] = []
  for name, x, label in names:
      lines.append(
          f"""[[component]]
name = "{name}"
type = "button"
vscope = 1
x = {x}
y = 552
w = 152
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
    lines: list[str] = []
    lines.append(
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
    )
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


def selection_vars() -> str:
    init_vals = {
        "selIndex": -1,
        "sel2Index": -1,
        "gTmp": 0,
    }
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
        "editMode",
        "gTmp",
    )
    lines: list[str] = []
    for name in names:
        val = init_vals.get(name, 0)
        extra = f"val = {val}\n" if name != "gTmp" else 'sta = 1\ntxt_maxl = 16\n'
        if name == "gTmp":
            lines.append(
                f"""[[component]]
name = "{name}"
type = "variable"
vscope = 1
{extra}
"""
            )
        else:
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


def build_page_toml() -> str:
    return (
        PAGE_HEADER
        + TOP_BAR
        + CONTEXT
        + matrix_buttons()
        + matrix_indicators()
        + cmd_panel()
        + pagination()
        + selection_vars()
    )


def touch_handlers_nx() -> str:
    # Matrix MCU touch: includes/touch.nx (touchCap + touchTm). Page defines touchAfterRelease.
    return ""


def pagination_handlers_nx() -> str:
    lines: list[str] = []
    for i in range(8):
        lines.append(
            f"on bPg{i}.up:\n  sel2SetIndex({i})\n  sys1={i}\n  grpFillDemoCells()\n\n"
        )
    return "".join(lines)


def write_outputs(pages_dir: Path, nx_path: Path | None = None) -> None:
    pages_dir.mkdir(parents=True, exist_ok=True)
    (pages_dir / "group.page.toml").write_text(build_page_toml(), encoding="utf-8")
    if nx_path is not None:
        marker_start = "// AUTO_TOUCH_START"
        marker_end = "// AUTO_TOUCH_END"
        stub = marker_start + "\n" + touch_handlers_nx() + pagination_handlers_nx() + marker_end
        if nx_path.exists():
            text = nx_path.read_text(encoding="utf-8")
            if marker_start in text:
                pre = text.split(marker_start)[0]
                post = text.split(marker_end)[1] if marker_end in text else ""
                nx_path.write_text(pre + stub + post, encoding="utf-8")
            else:
                nx_path.write_text(text + "\n" + stub, encoding="utf-8")
        else:
            nx_path.write_text(stub + "\n", encoding="utf-8")


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1]
    pages = root / "Новая папка" / "pages"
    write_outputs(pages)
    print("wrote group.page.toml")