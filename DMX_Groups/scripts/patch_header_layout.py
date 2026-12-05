"""Move pagination + cmd strip to header (y=122); shift matrix down by 46px."""
from __future__ import annotations

import re
from pathlib import Path

MATRIX_DELTA = 46
PAG_Y = 122
CMD_Y = 122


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
            if name and name.startswith("bPg") and y == 552:
                line = f"y = {PAG_Y}\n"
            elif name and name.startswith("bCmd") and y == 492:
                line = f"y = {CMD_Y}\n"
            elif name and (re.fullmatch(r"b\d+", name) or re.fullmatch(r"p\d+", name)):
                if y >= 128 and y < 500:
                    line = f"y = {y + MATRIX_DELTA}\n"
        out.append(line)
    path.write_text("".join(out), encoding="utf-8")
    print("patched", path.name)


def main() -> None:
    pages = Path(__file__).resolve().parents[1] / "Новая папка" / "pages"
    groups = pages / "groups.page.toml"
    if groups.is_file():
        patch_page(groups)


if __name__ == "__main__":
    main()