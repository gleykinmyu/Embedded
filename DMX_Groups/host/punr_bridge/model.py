"""Thin wrapper — prefer PunrApplication in punr_app.py."""
from __future__ import annotations

from .punr_app import (
    MATRIX_PAGE_SIZE,
    PAGE_CATALOGS,
    PAGE_CHANNELS,
    PAGE_GROUPS,
    PAGE_KEYBDA,
    PAGE_MAIN,
    PAGE_MSGBOX,
    PAGE_PASSWORD,
    PAGE_SETTINGS,
    MatrixKind,
    PunrApplication,
)

# Legacy alias
PunrModel = PunrApplication

PAGE_MATRIX_GROUPS = PAGE_GROUPS
PAGE_MATRIX_CHANNELS = PAGE_CHANNELS
MATRIX_GROUPS = int(MatrixKind.GROUPS)
MATRIX_CHANNELS = int(MatrixKind.CHANNELS)