"""Build HMI refresh command batches — MCU owns labels, pics, indicators (§9)."""
from __future__ import annotations

from .hmi_commands import set_pic, set_pic2, set_text, vis
from .punr_app import MatrixKind, PunrApplication, MATRIX_PAGE_SIZE

MATRIX_PAGE = "groups"

PIC_OBJ_NORM = 7
PIC_OBJ_PRESS = 8
PIC_EMPTY_NORM = 29
PIC_EMPTY_PRESS = 30
PIC_IND_ON = 31
PIC_IND_MIXED = 32


def format_cell_text(line1: str, line2: str) -> str:
    if not line1 and not line2:
        return ""
    if line2:
        return f"  {line1}\r  {line2}"
    return f"  {line1}\r  "


def matrix_refresh_commands(app: PunrApplication) -> list[str]:
    """Pagination bPg0..7, matrix b0..29, indicators p0..29."""
    cmds: list[str] = []
    for i, label in enumerate(app.pagination.labels_for_bank()):
        cmds.append(set_text(f"{MATRIX_PAGE}.bPg{i}", label))
    for cell in range(MATRIX_PAGE_SIZE):
        line1, line2 = app.cell_label(cell)
        cmds.append(set_text(f"{MATRIX_PAGE}.b{cell}", format_cell_text(line1, line2)))
        btn_pic, btn_press, show_ind, ind_pic = app.cell_chrome(cell)
        cmds.append(set_pic(f"{MATRIX_PAGE}.b{cell}", btn_pic))
        cmds.append(set_pic2(f"{MATRIX_PAGE}.b{cell}", btn_press))
        if show_ind:
            cmds.append(vis(f"{MATRIX_PAGE}.p{cell}", 1))
            cmds.append(set_pic(f"{MATRIX_PAGE}.p{cell}", ind_pic))
        else:
            cmds.append(vis(f"{MATRIX_PAGE}.p{cell}", 0))
    return cmds