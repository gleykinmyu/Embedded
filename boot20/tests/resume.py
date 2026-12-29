"""Exercise fresh Client instances against the same retained receiver."""
import struct
import sys
import unittest
import zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from boot20.client import Client, frame


class Receiver:
    def __init__(self, flags=75):
        self.flags = flags
        self.data = bytearray()
        self.tag = None
        self.commands = []
        self.cut = True
        self.begins = 0

    def write(self, packet):
        cmd, pos = struct.unpack_from('<BI', packet, 1)
        body = packet[7:-2]
        self.commands.append((cmd, pos))
        extra = b''
        code = 0
        if cmd == 1:
            extra = struct.pack('<BBIIB', 1, 128, 42, 65536, self.flags)
        elif cmd == 9:
            assert not self.tag and len(body) <= 128
            self.begins += 1
            self.tag = body[:12]
            self.size = pos
        elif cmd == 10:
            if self.tag != body or self.size != pos:
                code = 5
        elif cmd == 3:
            if pos != len(self.data):
                raise AssertionError('repeated or skipped bytes')
            self.data.extend(body)
            if self.cut:
                self.cut = False
                raise ConnectionError('lost before ACK')
        elif cmd not in (5, 6):
            raise AssertionError(cmd)
        self.reply = frame(cmd | 128, len(self.data), bytes([code, cmd - 3 if cmd in (5, 6) else int(bool(self.tag))]) + extra)
        return len(packet)

    def read(self, n):
        return self.reply


class Resume(unittest.TestCase):
    image = bytes(range(256)) * 16

    def test_raw_and_zlib(self):
        for mode in ('none', 'zlib'):
            port = Receiver()
            def send(data, signature, identity=b'image'):
                Client(port).upload(data, board=42, metadata=signature, compression=mode,
                                    resume=True, resume_identity=identity)
            with self.assertRaises(ConnectionError):
                send(self.image, b'a')
            with self.assertRaises(IOError):
                send(self.image, b'b', b'wrong')
            with self.assertRaises(IOError):
                send(self.image[::-1], b'a')
            with self.assertRaises(BlockingIOError):
                Client(port).upload(self.image, board=42)
            self.assertEqual(len(port.data), 128)
            send(self.image, b'b')
            self.assertEqual(port.begins, 1)
            self.assertEqual(self.image, port.data if mode == 'none' else zlib.decompress(port.data))

    def test_last_block(self):
        port = Receiver()
        with self.assertRaises(ConnectionError):
            Client(port).upload(b'last', board=42, resume=True)
        Client(port).upload(b'last', board=42, resume=True)
        self.assertEqual([c for c, _ in port.commands], [1, 9, 3, 1, 10, 5, 6])

    def test_preflight(self):
        for flags, meta, mode in ((11, b'', 'none'), (75, bytes(117), 'none'), (75, bytes(116), 'zlib')):
            port = Receiver(flags)
            with self.assertRaises(ValueError):
                Client(port).upload(self.image, board=42, metadata=meta, compression=mode, resume=True)
            self.assertEqual(port.commands, [(1, 0)])


if __name__ == '__main__':
    unittest.main()
