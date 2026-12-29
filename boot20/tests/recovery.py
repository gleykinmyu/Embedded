"""Compact recovery must never restart a busy or ambiguous transaction."""
from pathlib import Path
import struct
import sys
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from boot20.client import Client, frame, SessionLost


class Port:
    def __init__(self, case):
        self.case = case
        self.starts = []
        self.commands = []
        self.image = bytearray()

    def write(self, request):
        cmd = request[1]
        pos = int.from_bytes(request[2:6], 'little')
        body = request[7:-2]
        self.commands.append(cmd)
        code, state, extra = 0, 1, b''
        if cmd == 1:
            state = int(bool(self.starts) and self.case == 'busy')
            if self.starts and self.case == 'stale':
                pos = 32
            board = 43 if self.starts and self.case == 'changed' else 42
            extra = struct.pack('<BBIIB', 1, 32, board, 65536, 8)
        elif cmd == 2:
            self.starts.append(request)
            self.image.clear()
            pos = 0
        elif cmd == 3:
            assert pos == len(self.image)
            if pos == 32 and (len(self.starts) == 1 or self.case == 'twice'):
                code = 6 if self.case == 'data' else 5
                state = int(self.case == 'owned')
                pos = 32 if self.case == 'nonzero' else 0
            else:
                self.image.extend(body)
                pos += len(body)
        elif cmd in (5, 6):
            pos = len(self.image)
            state = cmd - 3
        self.reply = frame(cmd | 128, pos, bytes((code, state)) + extra)
        if self.case == 'bad_crc' and code:
            self.reply = self.reply[:-1] + bytes([self.reply[-1] ^ 1])
        if (self.case == 'lost_begin' and cmd == 2) or (self.case == 'lost_activate' and cmd == 6):
            self.reply = b''
        return len(request)

    def read(self, count):
        return self.reply


class Recovery(unittest.TestCase):
    def test_serial_diagnostics(self):
        from boot20.serial_port import SerialPort
        import io
        port = SerialPort.__new__(SerialPort)
        port.timeout = 1
        log = bytearray()
        port.on_noise = log.extend
        reply = frame(131, 0, bytes((5, 0)))
        port.stream = io.BytesIO(b"ESP-ROM:abc\nrst:0x1\n" + reply)
        self.assertEqual(port.read(11), reply)
        self.assertEqual(log, b"ESP-ROM:abc\nrst:0x1\n")

    sample = bytes(range(256)) * 10

    def test_restart(self):
        import zlib
        port = Port('idle')
        events = []
        Client(port).upload(self.sample, board=42, compression='auto', restart_on_loss=True,
                            on_restart=lambda error: events.append(error.offset))
        self.assertEqual(events, [32])
        self.assertEqual(len(port.starts), 2)
        self.assertEqual(port.starts[0], port.starts[1])
        self.assertEqual(zlib.decompress(port.image), self.sample)
        self.assertEqual(port.commands.count(6), 1)

    def test_refuse(self):
        for case in ('busy', 'stale', 'changed', 'data', 'owned', 'nonzero', 'bad_crc', 'lost_begin'):
            with self.subTest(case=case):
                port = Port(case)
                with self.assertRaises(IOError):
                    Client(port).upload(self.sample, board=42, restart_on_loss=True)
                self.assertEqual(len(port.starts), 1)

    def test_limit(self):
        for enabled in (True, False):
            port = Port('twice')
            with self.assertRaises(SessionLost):
                Client(port).upload(self.sample, board=42, restart_on_loss=enabled)
            self.assertEqual(len(port.starts), 2 if enabled else 1)

    def test_activation(self):
        port = Port('lost_activate')
        with self.assertRaises(IOError):
            Client(port).upload(self.sample[:16], board=42, restart_on_loss=True)
        self.assertEqual(port.commands, [1, 2, 3, 5, 6])


if __name__ == '__main__':
    unittest.main()
