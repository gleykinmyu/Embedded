"""Host envelope regressions, no ESP-IDF dependency."""
from pathlib import Path
import struct
import sys
import unittest
import zlib
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from boot20.client import Client, Info


class Target(Client):
    def __init__(self, flags=11):
        self.flags = flags
        self.commands = []
        self.port = None

    def info(self):
        return Info(1, 128, 42, 65536, self.flags)

    def exchange(self, cmd, expected=None, offset=0, body=b''):
        self.commands.append((cmd, expected, offset, body))


class Compression(unittest.TestCase):
    sample = bytes(range(256)) * 128
    meta = bytes(range(104))

    def test_optional(self):
        for flags in (3, 11):
            t = Target(flags)
            t.upload(self.sample, board=42, metadata=self.meta)
            self.assertEqual(t.commands[0], (2, 0, len(self.sample), self.meta))
            self.assertEqual(b"".join(x[3] for x in t.commands[1:-2]), self.sample)

    def test_wire(self):
        t = Target()
        t.upload(self.sample, board=42, metadata=self.meta, compress=True)
        start, *writes, finish, activate = t.commands
        packed = b"".join(x[3] for x in writes)
        self.assertEqual(start, (2, 0, len(packed),
                                b"ZL01" + struct.pack("<I", len(self.sample)) + self.meta))
        self.assertEqual(zlib.decompress(packed), self.sample)
        self.assertLess(len(packed), len(self.sample))
        self.assertEqual(finish[:2], (5, len(packed)))
        self.assertEqual(activate[:2], (6, len(packed)))
        for i, (cmd, end, off, data) in enumerate(writes):
            self.assertEqual((cmd, end, off), (3, i*128+len(data), i*128))

    def test_preflight(self):
        for flags, data, meta in ((3, self.sample, self.meta), (11, b"tiny", self.meta),
                                  (11, self.sample, bytes(121)), (11, bytes(65537), self.meta)):
            t = Target(flags)
            with self.assertRaises(ValueError):
                t.upload(data, board=42, metadata=meta, compress=True)
            self.assertEqual(t.commands, [])


if __name__ == "__main__":
    unittest.main()
