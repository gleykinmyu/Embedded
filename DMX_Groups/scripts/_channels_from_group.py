from __future__ import annotations

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
src = (ROOT / "Новая папка/pages/group.page.toml").read_text(encoding="utf-8")
dst = src.replace('name = "group"', 'name = "channels"', 1)
dst = dst.replace(
    'pic = "ui/tab/active"\npic2 = "ui/tab/active_pressed"\nbco = "#1C211E"\nbco2 = "#38434A"\npco = "#EEEEEE"\ntxt = "ГРУППЫ"',
    'pic = "ui/tab/normal"\npic2 = "ui/tab/pressed"\nbco = "#1C211E"\nbco2 = "#38434A"\npco = "#EEEEEE"\ntxt = "ГРУППЫ"',
    1,
)
dst = dst.replace(
    'pic = "ui/tab/normal"\npic2 = "ui/tab/pressed"\nbco = "#1C211E"\nbco2 = "#38434A"\npco = "#EEEEEE"\ntxt = "КАНАЛЫ"',
    'pic = "ui/tab/active"\npic2 = "ui/tab/active_pressed"\nbco = "#1C211E"\nbco2 = "#38434A"\npco = "#EEEEEE"\ntxt = "КАНАЛЫ"',
    1,
)
dst = dst.replace('name = "tCountOn"', 'name = "tCtxTitle"', 1)
dst = dst.replace('txt = "ON: 0"', 'txt = "Каналы demo"', 1)
dst = dst.replace('name = "tCountMixed"', 'name = "tCtxCount"', 1)
dst = dst.replace('txt = "MIX: 0"', 'txt = "CH: 30"', 1)
dst = re.sub(r"\n\[\[component\]\]\nname = \"tCountSel\".*?\n\n", "\n", dst, flags=re.S)
dst = re.sub(
    r"\n\[\[component\]\]\nname = \"bEditMode\".*?\n\n",
    """
[[component]]
name = "bCtxBack"
type = "button"
x = 640
y = 74
w = 120
h = 44
vis = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "НАЗАД"
txt_maxl = 12
isbr = 1

""",
    dst,
    flags=re.S,
)
m = re.search(r"name = \"bCmdCreate\".*?name = \"bPgPrev\"", dst, re.S)
if not m:
    raise SystemExit("cmd block not found")
new_cmds = """name = "bCmdRename"
type = "button"
vscope = 1
x = 8
y = 492
w = 152
h = 44
sta = 0
vis = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "ПЕРЕИМ."
txt_maxl = 16
isbr = 1

[[component]]
name = "bCmdClearName"
type = "button"
vscope = 1
x = 168
y = 492
w = 152
h = 44
sta = 0
vis = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "ОЧИСТ."
txt_maxl = 16
isbr = 1

[[component]]
name = "bCmdDoneNames"
type = "button"
vscope = 1
x = 328
y = 492
w = 152
h = 44
sta = 0
vis = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "ГОТОВО"
txt_maxl = 16
isbr = 1

[[component]]
name = "bCmdAll"
type = "button"
vscope = 1
x = 8
y = 492
w = 120
h = 44
sta = 0
vis = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "ВСЕ"
txt_maxl = 12
isbr = 1

[[component]]
name = "bCmdSelected"
type = "button"
vscope = 1
x = 136
y = 492
w = 120
h = 44
sta = 0
vis = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "ВЫБР."
txt_maxl = 12
isbr = 1

[[component]]
name = "bCmdReset"
type = "button"
vscope = 1
x = 264
y = 492
w = 120
h = 44
sta = 0
vis = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "СБРОС"
txt_maxl = 12
isbr = 1

[[component]]
name = "bCmdCancel"
type = "button"
vscope = 1
x = 392
y = 492
w = 120
h = 44
sta = 0
vis = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "ОТМЕНА"
txt_maxl = 12
isbr = 1

[[component]]
name = "bCmdSave"
type = "button"
vscope = 1
x = 520
y = 492
w = 140
h = 44
sta = 0
vis = 0
style = 1
borderc = "#53636D"
font = "PUMS_18"
bco = "#38434A"
bco2 = "#53636D"
pco = "#EEEEEE"
txt = "СОХР."
txt_maxl = 12
isbr = 1

[[component]]
name = "bPgPrev\""""
dst = dst[: m.start()] + new_cmds + dst[m.end() :]
dst = dst.replace('name = "editMode"', 'name = "chMode"', 1)
if 'name = "multiMask"' not in dst:
    dst = dst.replace(
        '[[component]]\nname = "chMode"',
        """[[component]]
name = "multiMask"
type = "variable"
vscope = 1
sta = 1

[[component]]
name = "multiSlots"
type = "variable"
vscope = 1
sta = 1

[[component]]
name = "multiAnchor"
type = "variable"
vscope = 1
sta = 1

[[component]]
name = "chMode\"""",
        1,
    )
out = ROOT / "Новая папка/pages/channels.page.toml"
out.write_text(dst, encoding="utf-8")
print("written", out)