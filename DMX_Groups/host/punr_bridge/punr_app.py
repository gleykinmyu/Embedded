"""Прикладная логика ПУНР (§7–9 ТЗ) — целевой код МК; сейчас для Python TCP bridge."""
from __future__ import annotations

from dataclasses import dataclass, field
from enum import IntEnum


class MatrixKind(IntEnum):
    GROUPS = 0
    CHANNELS = 1


class ChannelMode(IntEnum):
    ALL = 0
    GROUP = 1
    EDIT_NAMES = 2
    EDIT_MEMBERS = 3


class TouchPhase(IntEnum):
    RELEASE = 0
    PRESS = 1
    LONG = 2


PAGE_MAIN = 0
PAGE_GROUPS = 1
PAGE_CHANNELS = 2
PAGE_CATALOGS = 3
PAGE_SETTINGS = 4
PAGE_MSGBOX = 5
PAGE_KEYBDA = 6
PAGE_PASSWORD = 7

PAGE_MATRIX_GROUPS = PAGE_GROUPS
PAGE_MATRIX_CHANNELS = PAGE_CHANNELS
MATRIX_PAGE_SIZE = 30
MATRIX_RANGE_BUTTONS = 8

GROUPS_TOTAL = 96
CHANNELS_TOTAL = 480


@dataclass
class ChannelState:
    phys_index: int
    name: str = ""
    on: bool = False
    in_group_mask: bool = False


@dataclass
class GroupState:
    index: int
    name: str = ""
    member_ids: list[int] = field(default_factory=list)
    highlighted: bool = False


@dataclass
class PaginationMCU:
    total: int
    page_size: int = MATRIX_PAGE_SIZE
    range_slot: int = 0
    bank: int = 0

    def range_base_index(self) -> int:
        return self.bank * MATRIX_RANGE_BUTTONS + self.range_slot

    def page_base_object_index(self) -> int:
        return self.range_base_index() * self.page_size

    def labels_for_bank(self) -> list[str]:
        out: list[str] = []
        for i in range(MATRIX_RANGE_BUTTONS):
            start = (self.bank * MATRIX_RANGE_BUTTONS + i) * self.page_size + 1
            end = min(start + self.page_size - 1, self.total)
            if start > self.total:
                out.append("")
            else:
                out.append(f"{start}-{end}")
        return out


@dataclass
class PunrApplication:
    catalog_name: str = "Каталог demo"
    matrix_kind: MatrixKind = MatrixKind.GROUPS
    channel_mode: ChannelMode = ChannelMode.ALL
    groups_edit: bool = False
    pagination: PaginationMCU = field(
        default_factory=lambda: PaginationMCU(total=GROUPS_TOTAL)
    )
    selection_mask: int = 0
    sel_group_index: int = -1
    channels: list[ChannelState] = field(default_factory=list)
    groups: list[GroupState] = field(default_factory=list)
    auth: bool = False

    def __post_init__(self) -> None:
        if not self.channels:
            self.channels = [
                ChannelState(
                    i + 1,
                    name=f"Канал {i + 1}",
                    on=(i % 3 != 0),
                )
                for i in range(CHANNELS_TOTAL)
            ]
        if not self.groups:
            self.groups = [
                GroupState(i + 1, name=f"Группа {i + 1}")
                for i in range(GROUPS_TOTAL)
            ]

    def _sync_kind_from_page(self, page_id: int) -> bool:
        if page_id == PAGE_GROUPS:
            self.matrix_kind = MatrixKind.GROUPS
            return True
        if page_id == PAGE_CHANNELS:
            self.matrix_kind = MatrixKind.CHANNELS
            return True
        return False

    def _apply_pagination_total(self) -> None:
        want = CHANNELS_TOTAL if self.matrix_kind == MatrixKind.CHANNELS else GROUPS_TOTAL
        if self.pagination.total != want:
            self.pagination.total = want
            self.pagination.range_slot = 0
            self.pagination.bank = 0

    def on_touch(self, page_id: int, comp_id: int, phase: int) -> str:
        from .comp_ids import (
            COMP_NAV_CH,
            COMP_NAV_GRP,
            COMP_PG_NEXT,
            COMP_PG_PREV,
            channels_matrix_cell_from_comp_id,
            channels_pagination_slot_from_comp_id,
            groups_matrix_cell_from_comp_id,
            groups_pagination_slot_from_comp_id,
        )

        phase_n = TouchPhase(phase) if phase in (0, 1, 2) else TouchPhase.RELEASE

        if not self._sync_kind_from_page(page_id):
            return f"touch ignored page={page_id}"

        self._apply_pagination_total()

        pag_fn = (
            groups_pagination_slot_from_comp_id
            if self.matrix_kind == MatrixKind.GROUPS
            else channels_pagination_slot_from_comp_id
        )
        cell_fn = (
            groups_matrix_cell_from_comp_id
            if self.matrix_kind == MatrixKind.GROUPS
            else channels_matrix_cell_from_comp_id
        )

        if phase_n == TouchPhase.RELEASE:
            if comp_id == COMP_NAV_GRP and page_id == PAGE_GROUPS:
                self.matrix_kind = MatrixKind.GROUPS
                self._apply_pagination_total()
                return "matrix_kind=GROUPS"
            if comp_id == COMP_NAV_CH and page_id == PAGE_CHANNELS:
                self.matrix_kind = MatrixKind.CHANNELS
                self._apply_pagination_total()
                return "matrix_kind=CHANNELS"
            slot = pag_fn(comp_id)
            if slot is not None:
                if self.matrix_kind == MatrixKind.GROUPS:
                    self.pagination.bank = 0
                return self.on_pagination_touch(slot)
            if comp_id == COMP_PG_PREV:
                self.pagination.bank = max(0, self.pagination.bank - 1)
                return f"pagination bank={self.pagination.bank}"
            if comp_id == COMP_PG_NEXT:
                self.pagination.bank += 1
                return f"pagination bank={self.pagination.bank}"

        cell = cell_fn(comp_id)
        if cell is not None:
            return self._touch_matrix_cell(cell, phase_n)

        if self.matrix_kind == MatrixKind.GROUPS:
            return self._touch_groups(comp_id, phase_n)
        return self._touch_channels(comp_id, phase_n)

    def _touch_matrix_cell(self, cell: int, phase: TouchPhase) -> str:
        abs_i = self.pagination.page_base_object_index() + cell
        if phase == TouchPhase.PRESS:
            return f"matrix cell={cell} press"
        if phase == TouchPhase.LONG:
            return self._matrix_cell_long(abs_i, cell)
        if phase == TouchPhase.RELEASE:
            return self._matrix_cell_release(abs_i, cell)
        return f"matrix cell={cell}"

    def _matrix_cell_long(self, abs_i: int, cell: int) -> str:
        if self.matrix_kind == MatrixKind.CHANNELS:
            if self.channel_mode in (ChannelMode.EDIT_NAMES, ChannelMode.EDIT_MEMBERS):
                return f"channels edit: long ignored cell={cell}"
            if 0 <= abs_i < len(self.channels):
                ch = self.channels[abs_i]
                ch.on = not ch.on
                return f"channels long: CH {ch.phys_index} on={ch.on}"
            return f"channels long: empty cell={cell}"
        if 0 <= abs_i < len(self.groups):
            g = self.groups[abs_i]
            g.highlighted = not g.highlighted
            return f"groups long: #{g.index} highlight={g.highlighted}"
        return f"groups long: empty cell={cell}"

    def _matrix_cell_release(self, abs_i: int, cell: int) -> str:
        if self.matrix_kind == MatrixKind.GROUPS and self.groups_edit:
            return f"groups edit select cell={cell}"
        if self.matrix_kind == MatrixKind.CHANNELS:
            if self.channel_mode == ChannelMode.EDIT_NAMES:
                return f"channels edit name cell={cell}"
            if self.channel_mode == ChannelMode.EDIT_MEMBERS:
                return f"channels edit member cell={cell}"
            if 0 <= abs_i < len(self.channels):
                return f"channels info CH {self.channels[abs_i].phys_index}"
        elif 0 <= abs_i < len(self.groups):
            return f"groups open #{self.groups[abs_i].index}"
        return f"matrix release cell={cell}"

    def _touch_groups(self, comp_id: int, phase: TouchPhase) -> str:
        if phase == TouchPhase.LONG:
            return "groups: cmd long (ignored)"
        return "groups: cmd"

    def _touch_channels(self, comp_id: int, phase: TouchPhase) -> str:
        return "channels: cmd"

    def on_selection(self, mask: int) -> str:
        self.selection_mask = mask & 0xFFFFFFFF
        n = bin(self.selection_mask).count("1")
        return f"selection mask=0x{self.selection_mask:08X} count={n}"

    def on_pagination_touch(self, range_slot: int) -> str:
        if 0 <= range_slot < MATRIX_RANGE_BUTTONS:
            self.pagination.range_slot = range_slot
        return (
            f"pagination slot={self.pagination.range_slot} "
            f"base={self.pagination.page_base_object_index()}"
        )

    def cell_label(self, cell: int) -> tuple[str, str]:
        abs_i = self.pagination.page_base_object_index() + cell
        if self.matrix_kind == MatrixKind.GROUPS:
            if abs_i >= len(self.groups):
                if cell >= 28 and self.groups_edit:
                    return ("+", "")
                return ("", "")
            g = self.groups[abs_i]
            return (str(g.index), g.name)
        if abs_i >= len(self.channels):
            return ("", "")
        ch = self.channels[abs_i]
        return (str(ch.phys_index), ch.name)

    def cell_chrome(self, cell: int) -> tuple[int, int, bool, int]:
        PIC_OBJ_NORM = 7
        PIC_OBJ_PRESS = 8
        PIC_EMPTY_NORM = 29
        PIC_EMPTY_PRESS = 30
        PIC_IND_ON = 31
        PIC_IND_MIXED = 32

        abs_i = self.pagination.page_base_object_index() + cell
        if self.matrix_kind == MatrixKind.GROUPS:
            if abs_i >= len(self.groups):
                if cell >= 28 and self.groups_edit:
                    return PIC_EMPTY_NORM, PIC_EMPTY_PRESS, False, PIC_IND_ON
                return PIC_OBJ_NORM, PIC_OBJ_PRESS, False, PIC_IND_ON
            g = self.groups[abs_i]
            ind = PIC_IND_MIXED if g.highlighted else PIC_IND_ON
            return PIC_OBJ_NORM, PIC_OBJ_PRESS, True, ind
        if abs_i >= len(self.channels):
            return PIC_OBJ_NORM, PIC_OBJ_PRESS, False, PIC_IND_ON
        ch = self.channels[abs_i]
        if not ch.on:
            return PIC_OBJ_NORM, PIC_OBJ_PRESS, False, PIC_IND_ON
        ind = (
            PIC_IND_MIXED
            if not ch.in_group_mask and self.channel_mode == ChannelMode.GROUP
            else PIC_IND_ON
        )
        return PIC_OBJ_NORM, PIC_OBJ_PRESS, True, ind

    def hmi_refresh_commands(self) -> list[str]:
        from .matrix_sync import matrix_refresh_commands

        return matrix_refresh_commands(self)

    def apply_demo_hmi_state(self) -> list[str]:
        """§13: host demo on TCP connect — model + both matrix pages refreshed."""
        from .hmi_demo import demo_hmi_commands, populate_demo_model
        from .matrix_sync import matrix_refresh_commands

        populate_demo_model(self)
        cmds = demo_hmi_commands(self)
        saved_kind = self.matrix_kind
        saved_bank = self.pagination.bank
        saved_slot = self.pagination.range_slot
        for kind in (MatrixKind.GROUPS, MatrixKind.CHANNELS):
            self.matrix_kind = kind
            self._apply_pagination_total()
            cmds.extend(matrix_refresh_commands(self))
        self.matrix_kind = saved_kind
        self._apply_pagination_total()
        self.pagination.bank = saved_bank
        self.pagination.range_slot = saved_slot
        return cmds