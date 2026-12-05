import unittest

from host.punr_bridge.punr_app import (
    MatrixKind,
    PaginationMCU,
    PunrApplication,
    TouchPhase,
)


class TestPunrApp(unittest.TestCase):
    def test_pagination_labels(self) -> None:
        p = PaginationMCU(total=480)
        labels = p.labels_for_bank()
        self.assertEqual(labels[0], "1-30")
        self.assertEqual(labels[7], "211-240")

    def test_cell_label_groups(self) -> None:
        app = PunrApplication(matrix_kind=MatrixKind.GROUPS)
        a, b = app.cell_label(0)
        self.assertEqual(a, "1")

    def test_nav_sets_matrix_kind(self) -> None:
        from host.punr_bridge.comp_ids import COMP_NAV_CH, COMP_NAV_GRP

        app = PunrApplication(matrix_kind=MatrixKind.GROUPS)
        app.on_touch(1, COMP_NAV_CH, 0)
        self.assertEqual(app.matrix_kind, MatrixKind.CHANNELS)
        app.on_touch(1, COMP_NAV_GRP, 0)
        self.assertEqual(app.matrix_kind, MatrixKind.GROUPS)

    def test_touch_channels_edit_long_ignored(self) -> None:
        from host.punr_bridge.punr_app import ChannelMode

        from host.punr_bridge.comp_ids import COMP_B0

        app = PunrApplication(
            matrix_kind=MatrixKind.CHANNELS,
            channel_mode=ChannelMode.EDIT_NAMES,
        )
        msg = app.on_touch(1, COMP_B0, TouchPhase.LONG)
        self.assertIn("ignored", msg)

    def test_long_press_toggles_channel_on(self) -> None:
        from host.punr_bridge.comp_ids import COMP_B0

        app = PunrApplication(matrix_kind=MatrixKind.CHANNELS)
        before = app.channels[0].on
        app.on_touch(1, COMP_B0, TouchPhase.LONG)
        self.assertEqual(app.channels[0].on, not before)


if __name__ == "__main__":
    unittest.main()