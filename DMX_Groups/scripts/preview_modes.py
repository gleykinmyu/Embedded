"""Extra PNG previews: groups edit mode, channels multi-select (headless taps)."""
from __future__ import annotations

from pathlib import Path

from nxwright.mcp_server.headless import HeadlessSimulation

REPO = Path(__file__).resolve().parents[1]
SOURCE = REPO / "Новая папка"
OUT = REPO / "preview"


def _find(sim: HeadlessSimulation, name: str) -> dict:
    for comp in sim.components():
        if comp.get("name") == name:
            return comp
    raise KeyError(name)


def _tap(sim: HeadlessSimulation, name: str) -> None:
    c = _find(sim, name)
    x = c["x"] + c["w"] // 2
    y = c["y"] + c["h"] // 2
    sim.press(x, y)
    sim.release()
    sim.wait(400)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)

    sim = HeadlessSimulation(SOURCE, "groups")
    try:
        _tap(sim, "bEditMode")
        OUT.joinpath("groups_edit.png").write_bytes(sim.screen(picture=True)["png"])
    finally:
        sim.stop()

    sim = HeadlessSimulation(SOURCE, "channels")
    try:
        for _ in range(3):
            _tap(sim, "tCtxCount")
        _tap(sim, "b0")
        OUT.joinpath("channels_multi.png").write_bytes(sim.screen(picture=True)["png"])
    finally:
        sim.stop()

    print("Wrote preview/groups_edit.png and preview/channels_multi.png")


if __name__ == "__main__":
    main()