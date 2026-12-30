"""Host envelope regressions, no ESP-IDF dependency."""
from pathlib import Path
import struct
import subprocess
import tempfile
import sys
import unittest
from unittest.mock import patch
import zlib
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from boot20.client import Client, Info, update_single_slot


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

    def test_auto(self):
        for flags, data, meta, result in (
                (3, self.sample, self.meta, 'none'),
                (43, self.sample, self.meta, 'zlib'),
                (43, b'tiny', self.meta, 'none'),
                (11, b'x'*15, self.meta, 'none'),  # prefix costs more than savings
                (43, self.sample, bytes(121), 'none'),
                (43, self.sample, bytes(120), 'zlib')):
            t = Target(flags)
            events = []
            t.upload(data, board=42, metadata=meta, compression='auto',
                     on_selected=lambda *args: events.append(args))
            self.assertEqual(events, [(result, len(data), t.commands[0][2])])
            self.assertEqual(t.commands[0][3], meta if result == 'none' else
                             struct.pack('<4sI', b'ZL01', len(data)) + meta)

    def test_single_slot(self):
        header = struct.pack('<4I', 0, 42, 0, len(self.sample)).ljust(116, b'\0')
        for options, prefix in (({}, b'ZL01'), ({'compression': 'none'}, header[:4])):
            t = Target(43)
            with patch('boot20.client.Client', return_value=t):
                update_single_slot(None, header + self.sample, **options)
            self.assertEqual(t.commands[0][3][:4], prefix)
            self.assertTrue(t.commands[0][3].endswith(header))

    def test_missing_library(self):
        with patch.dict(sys.modules, heatshrink2=None):
            for flags, result in ((35, self.meta), (43, b'ZL01')):
                t = Target(flags)
                t.upload(self.sample, board=42, metadata=self.meta, compression='auto')
                self.assertTrue(t.commands[0][3].startswith(result))
            t = Target(43)
            with self.assertRaises(RuntimeError):
                t.upload(self.sample, board=42, compression='heatshrink')
            self.assertFalse(t.commands)

    def test_manual(self):
        for mode in ('zlib', 'none'):
            t = Target(43)
            t.upload(self.sample, board=42, compression=mode)
            self.assertEqual(t.commands[0][3][:4], b'ZL01' if mode == 'zlib' else b'')
        for mode in ('invalid', 'zlib', 'heatshrink'):
            t = Target(3)
            with self.assertRaises(ValueError):
                t.upload(self.sample, board=42, compression=mode)
            self.assertFalse(t.commands)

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
        # On short zero runs Heatshrink beats zlib, even with its larger prefix.
        t = Target(43)
        t.upload(bytes(24), board=42, compression='auto')
        self.assertEqual(t.commands[0][3][:4], b'HS01')
        for profile, w, look in ((1, 8, 3), (2, 9, 3), (3, 10, 4)):
            auto = Target(3 | profile << 4)
            auto.upload(self.sample, board=42, metadata=self.meta, compression='auto')
            self.assertEqual(auto.commands[0][3][:4], b'HS01')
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
