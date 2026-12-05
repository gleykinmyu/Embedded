"""Move pagination to bottom (y=552), cmd strip y=492, matrix up by 46px."""
from __future__ import annotations

import re
from pathlib import Path

CMD_Y = 552
PAG_Y = 552
MATRIX_DELTA = -46


def patch_page(path: Path) -> None:
    text = path.read_text(encoding="utf-8")
    lines = text.splitlines(keepends=True)
    name: str | None = None
    out: list[str] = []
    for line in lines:
        m = re.match(r'name = "([^"]+)"', line)
        if m:
            name = m.group(1)
        if line.strip().startswith("y = "):
            y = int(line.split("=", 1)[1].strip())
            if name and (name.startswith("bPg") or name in ("bPgPrev", "bPgNext")) and y == 122:
                line = f"y = {PAG_Y}\n"
            elif name and name.startswith("bCmd") and y in (122, 492):
                line = f"y = {CMD_Y}\n"
            elif name and (re.fullmatch(r"b\d+", name) or re.fullmatch(r"p\d+", name)):
                if y >= 170 and y <= 540:
                    line = f"y = {y + MATRIX_DELTA}\n"
        out.append(line)
    path.write_text("".join(out), encoding="utf-8")
    print("patched", path.name)


if __name__ == "__main__":
    pages = Path(__file__).resolve().parents[1] / "Новая папка" / "pages"
    patch_page(pages / "groups.page.toml")