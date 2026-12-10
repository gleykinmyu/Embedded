"""Component ids from nxwright dump of NDCC-refactor.HMI (2025-12 split pages)."""

PAGE_GROUPS = 1
PAGE_CHANNELS = 2

# Shared nav (same layout on groups + channels)
COMP_NAV_GRP = 3
COMP_NAV_CH = 4

# groups page matrix + pagination
GROUPS_COMP_B0 = 13
GROUPS_COMP_P0 = 43
GROUPS_MATRIX_CELL_COUNT = 30
GROUPS_COMP_PG_PREV = 83
GROUPS_COMP_PG0 = 84
GROUPS_COMP_PG7 = 91
GROUPS_COMP_PG_NEXT = 92

# channels page matrix + pagination
CHANNELS_COMP_B0 = 12
CHANNELS_COMP_P0 = 42
CHANNELS_MATRIX_CELL_COUNT = 30
CHANNELS_COMP_PG_PREV = 80
CHANNELS_COMP_PG0 = 81
CHANNELS_COMP_PG7 = 88
CHANNELS_COMP_PG_NEXT = 89

# Legacy aliases (groups)
PAGE_MATRIX = PAGE_GROUPS
COMP_B0 = GROUPS_COMP_B0
COMP_P0 = GROUPS_COMP_P0
MATRIX_CELL_COUNT = GROUPS_MATRIX_CELL_COUNT
COMP_PG_PREV = GROUPS_COMP_PG_PREV
COMP_PG0 = GROUPS_COMP_PG0
COMP_PG7 = GROUPS_COMP_PG7
COMP_PG_NEXT = GROUPS_COMP_PG_NEXT


def groups_pagination_slot_from_comp_id(comp_id: int) -> int | None:
    if GROUPS_COMP_PG0 <= comp_id <= GROUPS_COMP_PG7:
        return comp_id - GROUPS_COMP_PG0
    return None


def channels_pagination_slot_from_comp_id(comp_id: int) -> int | None:
    if CHANNELS_COMP_PG0 <= comp_id <= CHANNELS_COMP_PG7:
        return comp_id - CHANNELS_COMP_PG0
    return None


def groups_matrix_cell_from_comp_id(comp_id: int) -> int | None:
    if GROUPS_COMP_B0 <= comp_id < GROUPS_COMP_B0 + GROUPS_MATRIX_CELL_COUNT:
        return comp_id - GROUPS_COMP_B0
    return None


def channels_matrix_cell_from_comp_id(comp_id: int) -> int | None:
    if CHANNELS_COMP_B0 <= comp_id < CHANNELS_COMP_B0 + CHANNELS_MATRIX_CELL_COUNT:
        return comp_id - CHANNELS_COMP_B0
    return None


def pagination_slot_from_comp_id(comp_id: int) -> int | None:
    return groups_pagination_slot_from_comp_id(comp_id)


def matrix_cell_from_comp_id(comp_id: int) -> int | None:
    return groups_matrix_cell_from_comp_id(comp_id)