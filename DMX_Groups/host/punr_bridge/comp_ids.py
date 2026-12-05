"""Component ids on page `groups` (page_id=1). Regenerate after layout change via nxwright dump."""

PAGE_MATRIX = 1

# nav tabs
COMP_NAV_GRP = 3
COMP_NAV_CH = 4

# matrix grid (b0..b29, p0..p29)
COMP_B0 = 16
COMP_P0 = 46
MATRIX_CELL_COUNT = 30

# pagination row (nxwright dump object numbers)
COMP_PG_PREV = 88
COMP_PG0 = 89
COMP_PG7 = 96
COMP_PG_NEXT = 97


def pagination_slot_from_comp_id(comp_id: int) -> int | None:
    if COMP_PG0 <= comp_id <= COMP_PG7:
        return comp_id - COMP_PG0
    return None


def matrix_cell_from_comp_id(comp_id: int) -> int | None:
    if COMP_B0 <= comp_id < COMP_B0 + MATRIX_CELL_COUNT:
        return comp_id - COMP_B0
    return None