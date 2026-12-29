"""Host envelope regressions, no ESP-IDF dependency."""
from pathlib import Path
import struct
import subprocess
import tempfile
import sys
import unittest
import zlib
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from boot20.client import Client, Info


decoder = sys.argv.pop() if __name__ == "__main__" and len(sys.argv) == 2 and not sys.argv[1].startswith("-") else None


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

    def test_heatshrink_preflight(self):
        for flags, meta, other in ((11, self.meta, False), (43, bytes(119), False),
                                   (43, self.meta, True)):
            t = Target(flags)
            with self.assertRaises(ValueError):
                t.upload(self.sample, board=42, metadata=meta, heatshrink=True, compress=other)
            self.assertEqual(t.commands, [])

    def test_heatshrink(self):
        try:
            import heatshrink2
        except ImportError:
            self.skipTest("optional heatshrink2 unavailable")
        for profile, w, look in ((1, 8, 3), (2, 9, 3), (3, 10, 4)):
            t = Target(11 | profile << 4)
            t.upload(self.sample, board=42, metadata=self.meta, heatshrink=True)
            start, *writes, finish, activate = t.commands
            packed = b"".join(x[3] for x in writes)
            header = struct.pack("<4sIBB", b"HS01", len(self.sample), w, look)
            self.assertEqual(start, (2, 0, len(packed), header + self.meta))
            self.assertEqual(heatshrink2.decompress(packed, window_sz2=w, lookahead_sz2=look),
                             self.sample)

    @unittest.skipUnless(decoder, "pass the C++ decoder executable to run interoperability tests")
    def test_wrapping_history(self):
        try:
            import heatshrink2
        except ImportError:
            self.skipTest("optional heatshrink2 unavailable")
        with tempfile.TemporaryDirectory() as folder:
            raw = Path(folder) / "raw"
            for data in (bytes(4096), self.sample + b"short tail"):
                raw.write_bytes(data)
                streams = []
                for w, look in ((8, 3), (9, 3), (10, 4)):
                    stream = Path(folder) / str(w)
                    stream.write_bytes(heatshrink2.compress(data, window_sz2=w, lookahead_sz2=look))
                    streams.append(stream)
                subprocess.run([decoder, raw, *streams], check=True)

    def test_preflight(self):
        for flags, data, meta in ((3, self.sample, self.meta), (11, b"tiny", self.meta),
                                  (11, self.sample, bytes(121)), (11, bytes(65537), self.meta)):
            t = Target(flags)
            with self.assertRaises(ValueError):
                t.upload(data, board=42, metadata=meta, compress=True)
            self.assertEqual(t.commands, [])


if __name__ == "__main__":
    unittest.main()
