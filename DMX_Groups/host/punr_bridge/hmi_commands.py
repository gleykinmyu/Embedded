"""Nextion serial instruction strings (host → panel over TCP debug link)."""
from __future__ import annotations

TERMINATOR = b"\xff\xff\xff"


def _escape_txt(value: str) -> str:
    return value.replace("\\", "\\\\").replace('"', '\\"')


def set_text(comp_name: str, value: str) -> str:
    """comp_name includes page prefix, e.g. ``groups.bPg0``."""
    return f'{comp_name}.txt="{_escape_txt(value)}"'


def set_pic(comp_name: str, pic_id: int) -> str:
    return f"{comp_name}.pic={pic_id}"


def set_pic2(comp_name: str, pic_id: int) -> str:
    return f"{comp_name}.pic2={pic_id}"


def vis(comp_name: str, visible: int) -> str:
    return f"vis {comp_name},{int(visible)}"


def encode_command(line: str) -> bytes:
    return line.encode("utf-8") + TERMINATOR