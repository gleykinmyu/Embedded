"""Save PNG previews of Switch Controller main pages via nxwright HeadlessSimulation."""
from __future__ import annotations

from pathlib import Path

from nxwright.mcp_server.headless import HeadlessSimulation

REPO = Path(__file__).resolve().parents[1]
SOURCE = REPO / "Новая папка"
OUT = REPO / "preview"

PAGES = (
    "main",
    "groups",
    "channels",
    "catalogs",
    "settings",
    "msgbox",
    "keybdA",
    "password",
)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    saved: list[Path] = []
    for name in PAGES:
        sim = HeadlessSimulation(SOURCE, name)
        try:
            shot = sim.screen(picture=True)
            path = OUT / f"{name}.png"
            path.write_bytes(shot["png"])
            saved.append(path)
        finally:
            sim.stop()
    print("Saved", len(saved), "previews:")
    for path in saved:
        print(path)


if __name__ == "__main__":
    main()
    print("For edit/multi modes run: python scripts/preview_modes.py")