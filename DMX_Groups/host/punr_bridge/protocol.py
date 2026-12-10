"""Parse HMI → host serial bytes (printh / prints from includes/events.nx + touch.nx)."""
from __future__ import annotations

from dataclasses import dataclass
from enum import IntEnum
from typing import Iterator


class MsgKind(IntEnum):
    TOUCH = 0x65
    SELECTION = 0x7B
    MSGBOX = 0x7C
    KEYBOARD = 0x7D
    PASSWORD = 0x7E


@dataclass(frozen=True)
class TouchMsg:
    page_id: int
    comp_id: int
    event: int  # 0 release, 1 press, 2 long


@dataclass(frozen=True)
class SelectionMsg:
    mask: int


@dataclass(frozen=True)
class MsgBoxMsg:
    request_id: int
    button_index: int


@dataclass(frozen=True)
class KeyboardMsg:
    request_id: int
    result: int
    text: str


@dataclass(frozen=True)
class PasswordMsg:
    request_id: int
    result: int
    secret: str


HmiMessage = TouchMsg | SelectionMsg | MsgBoxMsg | KeyboardMsg | PasswordMsg


def _byte(val: int) -> int:
    return val & 0xFF


def _i32_from_le(b: bytes) -> int:
    if len(b) < 4:
        b = b.ljust(4, b"\x00")
    v = int.from_bytes(b[:4], "little", signed=True)
    return v


class HmiStreamParser:
    """Incremental parser for bytes emitted by the panel (printh args as bytes)."""

    def __init__(self) -> None:
        self._buf = bytearray()
        self._pending_prints: str | None = None

    def feed(self, data: bytes) -> list[HmiMessage]:
        out: list[HmiMessage] = []
        self._buf.extend(data)
        out.extend(self._drain())
        return out

    def _drain(self) -> list[HmiMessage]:
        messages: list[HmiMessage] = []
        while True:
            if len(self._buf) >= 3 and self._buf[-3:] == b"\xff\xff\xff":
                frame = bytes(self._buf[:-3])
                del self._buf[-3:]
                if frame:
                    msg = self._decode_printh_frame(frame)
                    if msg is not None:
                        if isinstance(msg, tuple):
                            kind, payload = msg
                            if kind == "prints_pending":
                                self._pending_prints = payload  # type: ignore[assignment]
                            elif kind == "keyboard":
                                text = self._pending_prints or ""
                                self._pending_prints = None
                                messages.append(
                                    KeyboardMsg(payload[0], payload[1], text)  # type: ignore[index]
                                )
                            elif kind == "password":
                                text = self._pending_prints or ""
                                self._pending_prints = None
                                messages.append(
                                    PasswordMsg(payload[0], payload[1], text)  # type: ignore[index]
                                )
                        else:
                            messages.append(msg)
                continue
            if not self._buf:
                break
            # strings from prints …,0 — NUL-terminated
            if b"\x00" in self._buf and self._pending_prints is None:
                raw, rest = self._buf.split(b"\x00", 1)
                try:
                    self._pending_prints = raw.decode("koi8-r", errors="replace")
                except Exception:
                    self._pending_prints = raw.decode("utf-8", errors="replace")
                self._buf = bytearray(rest)
                continue
            break
        return messages

    def _decode_printh_frame(self, frame: bytes) -> HmiMessage | tuple[str, object] | None:
        if not frame:
            return None
        tag = frame[0]
        rest = frame[1:]
        if tag == MsgKind.TOUCH:
            if len(rest) < 3:
                return TouchMsg(0, 0, 0)
            return TouchMsg(_byte(rest[0]), _byte(rest[1]), _byte(rest[2]))
        if tag == MsgKind.SELECTION:
            mask = rest[0] if len(rest) == 1 else _i32_from_le(rest[:4])
            return SelectionMsg(mask)
        if tag == MsgKind.MSGBOX:
            if len(rest) < 2:
                return MsgBoxMsg(0, 0)
            return MsgBoxMsg(_byte(rest[0]), _byte(rest[1]))
        if tag == MsgKind.KEYBOARD:
            if len(rest) < 2:
                return None
            return ("keyboard", (_byte(rest[0]), _byte(rest[1])))
        if tag == MsgKind.PASSWORD:
            if len(rest) < 2:
                return None
            return ("password", (_byte(rest[0]), _byte(rest[1])))
        return None


def iter_messages(chunks: Iterator[bytes]) -> Iterator[HmiMessage]:
    parser = HmiStreamParser()
    for chunk in chunks:
        for msg in parser.feed(chunk):
            yield msg