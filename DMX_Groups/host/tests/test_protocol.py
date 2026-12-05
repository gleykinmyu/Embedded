import unittest

from host.punr_bridge.protocol import HmiStreamParser, MsgKind, TouchMsg


class TestHmiStreamParser(unittest.TestCase):
    def test_touch_frame(self) -> None:
        p = HmiStreamParser()
        msgs = p.feed(bytes([MsgKind.TOUCH, 1, 42, 0, 0xFF, 0xFF, 0xFF]))
        self.assertEqual(len(msgs), 1)
        self.assertIsInstance(msgs[0], TouchMsg)
        self.assertEqual(msgs[0].page_id, 1)
        self.assertEqual(msgs[0].comp_id, 42)
        self.assertEqual(msgs[0].event, 0)


if __name__ == "__main__":
    unittest.main()