"""Compatibility import for the F407 bench."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'boot20' / 'tools'))
from boot20 import frame, update_single_slot as update
