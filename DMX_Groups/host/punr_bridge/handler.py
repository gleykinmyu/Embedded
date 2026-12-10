"""Dispatch parsed HMI messages to PunrApplication."""
from __future__ import annotations

import logging
from typing import Callable

from .punr_app import PAGE_CHANNELS, PAGE_GROUPS, PunrApplication
from .protocol import (
    HmiMessage,
    KeyboardMsg,
    MsgBoxMsg,
    PasswordMsg,
    SelectionMsg,
    TouchMsg,
)

log = logging.getLogger(__name__)


class PunrHandler:
    def __init__(self, model: PunrApplication | None = None) -> None:
        self.model = model or PunrApplication()
        self.on_log: Callable[[str], None] | None = None
        self._pending_commands: list[str] = []

    def drain_pending_commands(self) -> list[str]:
        out = self._pending_commands[:]
        self._pending_commands.clear()
        return out

    def _emit(self, line: str) -> None:
        log.info("%s", line)
        if self.on_log:
            self.on_log(line)

    def _queue_matrix_refresh(self) -> None:
        self._pending_commands.extend(self.model.hmi_refresh_commands())

    def handle(self, msg: HmiMessage) -> None:
        self._pending_commands.clear()
        if isinstance(msg, TouchMsg):
            self._emit(self.model.on_touch(msg.page_id, msg.comp_id, msg.event))
            if msg.page_id in (PAGE_GROUPS, PAGE_CHANNELS) and msg.event in (0, 2):
                self._queue_matrix_refresh()
            return
        if isinstance(msg, SelectionMsg):
            self._emit(self.model.on_selection(msg.mask))
            return
        if isinstance(msg, MsgBoxMsg):
            self._emit(
                f"msgbox req={msg.request_id} btn={msg.button_index}"
            )
            return
        if isinstance(msg, KeyboardMsg):
            self._emit(
                f"keyboard req={msg.request_id} result={msg.result} text={msg.text!r}"
            )
            return
        if isinstance(msg, PasswordMsg):
            self._emit(
                f"password req={msg.request_id} result={msg.result} len={len(msg.secret)}"
            )
            return