"""Build HMI refresh command batches — MCU owns labels, pics, indicators (§9)."""
from __future__ import annotations

from .hmi_commands import set_pic, set_pic2, set_text, vis
from .punr_app import MatrixKind, PunrApplication, MATRIX_PAGE_SIZE


def matrix_page_name(app: PunrApplication) -> str:
    return "channels" if app.matrix_kind == MatrixKind.CHANNELS else "groups"


def format_cell_text(line1: str, line2: str) -> str:
    if not line1 and not line2:
        return ""
    if line2:
        return f"  {line1}\r  {line2}"
    return f"  {line1}\r  "


def matrix_refresh_commands(app: PunrApplication) -> list[str]:
    """Pagination bPg0..7, matrix b0..29, indicators p0..29."""
    page = matrix_page_name(app)
    cmds: list[str] = []
    for i, label in enumerate(app.pagination.labels_for_bank()):
        cmds.append(set_text(f"{page}.bPg{i}", label))
    for cell in range(MATRIX_PAGE_SIZE):
        line1, line2 = app.cell_label(cell)
        cmds.append(set_text(f"{page}.b{cell}", format_cell_text(line1, line2)))
        btn_pic, btn_press, show_ind, ind_pic = app.cell_chrome(cell)
        cmds.append(set_pic(f"{page}.b{cell}", btn_pic))
        cmds.append(set_pic2(f"{page}.b{cell}", btn_press))
        if show_ind:
            cmds.append(vis(f"{page}.p{cell}", 1))
            cmds.append(set_pic(f"{page}.p{cell}", ind_pic))
        else:
            cmds.append(vis(f"{page}.p{cell}", 0))
    return cmds