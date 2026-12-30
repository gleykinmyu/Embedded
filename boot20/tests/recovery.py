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
        if self.case == 'wrong_state' and cmd == 5:
            state = 1
        self.reply = frame(cmd | 128, pos, bytes((code, state)) + extra)
        if self.case == 'bad_crc' and code:
            self.reply = self.reply[:-1] + bytes([self.reply[-1] ^ 1])
        if (self.case == 'lost_begin' and cmd == 2) or (self.case == 'lost_activate' and cmd == 6):
            self.reply = b''
        return len(request)

    def read(self, count):
        return self.reply


class Recovery(unittest.TestCase):
    def test_stale_rpc_deadline(self):
        from unittest.mock import Mock, patch
        from boot20.wb_rtu import Wire
        wire = Wire.__new__(Wire)
        wire.address, wire.id, wire.path, wire.topic, wire.frame_timeout = 17, 0, 'test', 'test', 3
        wire.client, wire.inbox = Mock(), Mock()
        wire.ready = Mock()
        wire.client.publish.return_value.rc = 0
        wire.inbox.get.return_value = b'{"id":0}'
        with patch('boot20.wb_rtu.time.monotonic', side_effect=[0, 1, 4]):
            with self.assertRaises(TimeoutError):
                wire.read(8100, 1)
        wire.inbox.get.assert_called_once_with(timeout=3)

    def test_wb_reconnect(self):
        import threading
        from unittest.mock import Mock
        from boot20.wb_rtu import Wire
        w = Wire.__new__(Wire)
        w.ready, w.topic, client = threading.Event(), "rpc", Mock()
        ok, denied = Mock(is_failure=False), Mock(is_failure=True)
        for i in range(2):
            w._connected(client, None, None, ok, None)
            self.assertFalse(w.ready.is_set())
            w._subscribed(client, None, i, [denied], None)
            self.assertFalse(w.ready.is_set())
            w._subscribed(client, None, i, [ok], None)
            self.assertTrue(w.ready.is_set())
        self.assertEqual(client.subscribe.call_count, 2)
        client.subscribe.assert_called_with("rpc/reply")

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

    def test_write_crc_retry(self):
        from unittest.mock import Mock
        for offset, state, attempts in ((32,1,3),(31,1,1),(32,0,1),(32,2,1)):
            port = Mock()
            port.write.return_value = 10
            port.read.return_value = frame(131,offset,bytes((6,state)))
            with self.assertRaises(IOError):
                Client(port).exchange(3,33,32,b'x')
            self.assertEqual(port.write.call_count,attempts)
        port = Mock()
        port.write.return_value = 10
        port.read.side_effect = [frame(131,32,bytes((6,1))),frame(131,33,bytes((0,1)))]
        self.assertEqual(Client(port).exchange(3,33,32,b'x')[:2], (33,1))
        self.assertEqual(port.write.call_args_list[0],port.write.call_args_list[1])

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

    def test_finish_state(self):
        port = Port('wrong_state')
        with self.assertRaisesRegex(IOError, 'unexpected state'):
            Client(port).upload(self.sample[:16], board=42, restart_on_loss=True)
        self.assertEqual(port.commands, [1, 2, 3, 5])

    def test_activation(self):
        port = Port('lost_activate')
        with self.assertRaises(IOError):
            Client(port).upload(self.sample[:16], board=42, restart_on_loss=True)
        self.assertEqual(port.commands, [1, 2, 3, 5, 6])


if __name__ == '__main__':
    unittest.main()
