import unittest

from host.punr_bridge.hmi_commands import encode_command, set_pic, set_text, vis
from host.punr_bridge.matrix_sync import format_cell_text, matrix_refresh_commands
from host.punr_bridge.punr_app import MatrixKind, PunrApplication


class TestHmiCommands(unittest.TestCase):
    def test_set_text_page_prefix(self) -> None:
        self.assertEqual(set_text("groups.bPg0", "1-30"), 'groups.bPg0.txt="1-30"')

    def test_set_text_escapes_quotes(self) -> None:
        self.assertEqual(
            set_text("groups.t0", 'say "hi"'),
            'groups.t0.txt="say \\"hi\\""',
        )

    def test_set_pic(self) -> None:
        self.assertEqual(set_pic("groups.p0", 12), "groups.p0.pic=12")

    def test_vis(self) -> None:
        self.assertEqual(vis("groups.bCmdDone", 1), "vis groups.bCmdDone,1")

    def test_encode_command_terminator(self) -> None:
        self.assertEqual(encode_command("groups.b0.txt=\"\""), b'groups.b0.txt=""\xff\xff\xff')

    def test_matrix_refresh_all_cells(self) -> None:
        app = PunrApplication(matrix_kind=MatrixKind.GROUPS)
        cmds = matrix_refresh_commands(app)
        self.assertEqual(len(cmds), 8 + 30 * 5)
        self.assertIn('groups.bPg0.txt="1-30"', cmds)
        self.assertIn(
            set_text("groups.b0", format_cell_text("1", "Группа 1")),
            cmds,
        )

    def test_format_cell_text(self) -> None:
        self.assertEqual(format_cell_text("1", "grp 1"), "  1\r  grp 1")

    def test_matrix_refresh_after_pagination(self) -> None:
        app = PunrApplication(matrix_kind=MatrixKind.GROUPS)
        app.on_pagination_touch(3)
        cmds = matrix_refresh_commands(app)
        self.assertIn(set_text("groups.bPg3", "91-96"), cmds)

    def test_matrix_refresh_channels_uses_channels_page(self) -> None:
        app = PunrApplication(matrix_kind=MatrixKind.CHANNELS)
        cmds = matrix_refresh_commands(app)
        self.assertTrue(
            all(
                c.startswith("channels.") or c.startswith("vis channels.")
                for c in cmds
            )
        )

    def test_touch_pagination_comp_id(self) -> None:
        from host.punr_bridge.comp_ids import COMP_PG0

        app = PunrApplication(matrix_kind=MatrixKind.GROUPS)
        msg = app.on_touch(1, COMP_PG0 + 2, 0)
        self.assertIn("slot=2", msg)


if __name__ == "__main__":
    unittest.main()