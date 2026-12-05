"""Thin wrapper — prefer PunrApplication in punr_app.py."""
from __future__ import annotations

from .punr_app import (
    MATRIX_PAGE_SIZE,
    PAGE_MATRIX_CHANNELS,
    PAGE_MATRIX_GROUPS,
    MatrixKind,
    PunrApplication,
)

# Legacy alias
PunrModel = PunrApplication

PAGE_MAIN = 0
PAGE_GROUPS = PAGE_MATRIX_GROUPS
PAGE_CHANNELS = PAGE_MATRIX_CHANNELS
PAGE_CATALOGS = 2
MATRIX_GROUPS = int(MatrixKind.GROUPS)
MATRIX_CHANNELS = int(MatrixKind.CHANNELS)