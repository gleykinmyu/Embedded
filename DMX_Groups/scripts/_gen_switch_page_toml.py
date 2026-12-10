"""One-off helper to emit matrix/nav/range TOML fragments for Switch Controller pages."""
from __future__ import annotations

COLS = (0, 206, 412, 618, 824)
ROWS = (144, 210, 276, 342, 408, 474)

BTN_STYLE = (
    'style = 1\n'
    'borderc = "#525152"\n'
    'bco = "#292829"\n'
    'bco2 = "#ffa600"\n'
    'pco = "#efebef"'
)


def matrix_buttons(txt_template: str = '  001\\r\\n ', include_sendkey: bool = True) -> str:
    lines: list[str] = []
    sk = "sendkey = 3\n" if include_sendkey else ""
    for i in range(30):
        x, y = COLS[i % 5], ROWS[i // 5]
        txt = txt_template
        if i == 0 and "NAME" not in txt_template:
            txt = '  001\\r\\n '
        lines.append(
            f"""[[component]]
name = "b{i}"
type = "button"
vscope = 1
{sk}x = {x}
y = {y}
w = 200
h = 60
{BTN_STYLE}
xcen = 0
txt = "{txt}"
txt_maxl = 24

"""
        )
    return "".join(lines)


def matrix_radios() -> str:
    lines: list[str] = []
    for i in range(30):
        x, y = COLS[i % 5], ROWS[i // 5]
        lines.append(
            f"""[[component]]
name = "r{i}"
type = "radio"
x = {x + 174}
y = {y + 10}
w = 20
h = 20
bco = "#00ff00"
pco = "#00ff00"
val = 0

"""
        )
    return "".join(lines)


def range_buttons() -> str:
    labels = (
        "1-30", "31-60", "61-90", "91-120", "121-150", "151-180",
        "181-210", "211-240", "241-270", "271-300",
    )
    xs = (1, 104, 207, 310, 413, 515, 618, 721, 824, 927)
    lines: list[str] = []
    for i, (x, label) in enumerate(zip(xs, labels)):
        lines.append(
            f"""[[component]]
name = "b{30 + i}"
type = "button"
vscope = 1
sendkey = 3
x = {x}
y = 552
w = 97
h = 48
{BTN_STYLE}
txt = "{label}"
txt_maxl = 24

"""
        )
    return "".join(lines)


def nav_toolbar() -> str:
    return """[[component]]
name = "bSettings"
type = "button"
x = 0
y = 0
w = 48
h = 48
lockobj = 1
sta = 2
style = 1
borderc = "#525152"
pic = "picture-0001"
bco = "#292829"
pic2 = "picture-0002"
bco2 = "#ffa600"
pco = "#efebef"
txt = ""
isbr = 1

[[component]]
name = "bMain"
type = "button"
sendkey = 1
x = 53
y = 0
w = 200
h = 48
lockobj = 1
style = 1
borderc = "#525152"
bco = "#292829"
bco2 = "#ffa600"
pco = "#efebef"
txt = "ГЛАВНАЯ"
txt_maxl = 20
isbr = 1

[[component]]
name = "bNavCh"
type = "button"
sendkey = 1
x = 259
y = 0
w = 200
h = 48
lockobj = 1
style = 1
borderc = "#525152"
bco = "#292829"
bco2 = "#ffa600"
pco = "#efebef"
txt = "КАНАЛЫ"
txt_maxl = 20
isbr = 1

[[component]]
name = "bNavGrp"
type = "button"
sendkey = 1
x = 465
y = 0
w = 200
h = 48
lockobj = 1
style = 1
borderc = "#525152"
bco = "#292829"
bco2 = "#ffa600"
pco = "#efebef"
txt = "ГРУППА"
txt_maxl = 20
isbr = 1

[[component]]
name = "bNavEdit"
type = "button"
sendkey = 1
x = 671
y = 0
w = 200
h = 48
lockobj = 1
style = 1
borderc = "#525152"
bco = "#292829"
bco2 = "#ffa600"
pco = "#efebef"
txt = "ГРУППЫ"
txt_maxl = 20
isbr = 1

[[component]]
name = "bNavSel"
type = "button"
sendkey = 1
x = 53
y = 54
w = 200
h = 48
lockobj = 1
style = 1
borderc = "#525152"
bco = "#292829"
bco2 = "#ffa600"
pco = "#efebef"
txt = "ВЫБОР"
txt_maxl = 20
isbr = 1

[[component]]
name = "bNavCat"
type = "button"
sendkey = 1
x = 259
y = 54
w = 200
h = 48
lockobj = 1
style = 1
borderc = "#525152"
bco = "#292829"
bco2 = "#ffa600"
pco = "#efebef"
txt = "ШОУ"
txt_maxl = 20
isbr = 1

"""


def page_header(name: str) -> str:
    return f"""[page]
name = "{name}"
type = "page"
x = 0
y = 0
w = 1024
h = 600
bco = "#101410"

"""


def _toolbar_button(name: str, x: int, y: int, w: int, txt: str) -> str:
    return f"""[[component]]
name = "{name}"
type = "button"
sendkey = 1
x = {x}
y = {y}
w = {w}
h = 48
lockobj = 1
style = 1
borderc = "#525152"
bco = "#292829"
bco2 = "#ffa600"
pco = "#efebef"
txt = "{txt}"
txt_maxl = 20
isbr = 1

"""


def write_pages(pages_dir: Path) -> None:
    pages_dir.mkdir(parents=True, exist_ok=True)

    def write(name: str, extra: str = "") -> None:
        body = page_header(name) + nav_toolbar() + extra
        (pages_dir / f"{name}.page.toml").write_text(body, encoding="utf-8")

    write("channels", matrix_buttons("  001\\r\\n ") + matrix_radios() + range_buttons())
    write(
        "group",
        _toolbar_button("bOn", 465, 54, 200, "ВКЛ")
        + _toolbar_button("bOff", 671, 54, 200, "ВЫКЛ")
        + matrix_buttons("  001\\r\\n ")
        + matrix_radios(),
    )
    write(
        "grpEdit",
        _toolbar_button("bCreate", 465, 54, 200, "СОЗДАТЬ")
        + _toolbar_button("bRename", 671, 54, 150, "ПЕРЕИМ.")
        + _toolbar_button("bDelete", 827, 54, 150, "УДАЛИТЬ")
        + matrix_buttons("  001\\r\\n  ГРУППА"),
    )
    write(
        "chSel",
        _toolbar_button("bSave", 465, 54, 200, "СОХРАНИТЬ")
        + _toolbar_button("bCancel", 671, 54, 200, "ОТМЕНА")
        + matrix_buttons("  001\\r\\n "),
    )


if __name__ == "__main__":
    from pathlib import Path

    write_pages(Path(__file__).resolve().parents[1] / "Новая папка" / "pages")
    print("generated channels, group, grpEdit, chSel")