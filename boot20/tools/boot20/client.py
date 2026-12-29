"""Compact v1 over a port with write(bytes) and read(count). One operation at a time."""
import binascii
import struct
from typing import NamedTuple


def frame(command, offset=0, body=b''):
    data = struct.pack('<BBIB', 0xa5, command, offset, len(body)) + body
    return data + struct.pack('<H', binascii.crc_hqx(data, 0xffff))


class Info(NamedTuple):
    version: int
    block: int
    board: int
    capacity: int
    flags: int


class Client:
    def __init__(self, port):
        self.port = port

    def exchange(self, cmd, expected=None, offset=0, body=b''):
        request = frame(cmd, offset, body)
        length = 22 if cmd == 1 else 11
        # No automatic retry of Begin, Activate, Abort or Close.
        for attempt in range(3):
            if self.port.write(request) != len(request):
                raise IOError('short write')
            try:
                reply = self.port.read(length)
            except TimeoutError:
                reply = b''
            if not reply and cmd in (1, 3, 4, 5) and attempt < 2:
                continue
            if len(reply) != length:
                raise IOError(('missing or partial acknowledgement', cmd))
            actual = int.from_bytes(reply[2:6], 'little')
            if reply != frame(cmd | 128, actual, reply[7:-2]):
                raise IOError(('invalid acknowledgement', cmd))
            if reply[7] == 5 and cmd == 2 and reply[8]:
                raise BlockingIOError('another update session owns the device')
            if reply[7]:
                raise IOError(('device status', cmd, reply[7]))
            if expected is not None and actual != expected:
                raise IOError(('unexpected offset', cmd, actual, expected))
            return actual, reply[8], reply[9:-2]

    def info(self):
        offset, state, data = self.exchange(1)
        if state:
            raise BlockingIOError(f'update already active at offset {offset}')
        return Info(*struct.unpack('<BBIIB', data))

    def progress(self):
        offset, state, _ = self.exchange(4)
        return offset, state

    def upload(self, payload, *, board, metadata=b'', activate=True, progress=None, compress=False, heatshrink=False):
        info = self.info()
        if (info.version != 1 or info.board != board or not info.block or
                not 0 < len(payload) <= info.capacity or len(metadata) > max(116, info.block)):
            raise ValueError('device or image mismatch')
        if heatshrink:
            profile = (info.flags >> 4) & 3
            if compress or not profile or len(metadata) + 10 > max(116, info.block):
                raise ValueError("Invalid or unsupported Heatshrink OTA request")
            try:
                import heatshrink2
            except ImportError as exc:
                raise RuntimeError("Install heatshrink2 for Heatshrink OTA") from exc
            w = profile + 7
            lookahead = 4 if w == 10 else 3
            packed = heatshrink2.compress(payload, window_sz2=w, lookahead_sz2=lookahead)
            if len(packed) >= len(payload):
                raise ValueError("Compression would not reduce transfer size")
            metadata = struct.pack("<4sIBB", b"HS01", len(payload), w, lookahead) + metadata
            payload = packed
        elif compress:
            if not info.flags & 8:
                raise ValueError("Target does not advertise zlib OTA, send without compression first")
            if len(metadata) + 8 > max(116, info.block):
                raise ValueError("Compressed metadata exceeds the Compact frame")
            import zlib
            packed = zlib.compress(payload, 9)
            if len(packed) >= len(payload):
                raise ValueError("Compression would not reduce transfer size")
            metadata = struct.pack("<4sI", b"ZL01", len(payload)) + metadata
            payload = packed
        self.exchange(2, 0, len(payload), metadata)
        # Only a register mailbox can replace an unread ACK. Every FC16 is
        # checked. The cumulative offset must match before the next window.
        window = getattr(self.port, 'write_window', 1)
        for i, pos in enumerate(range(0, len(payload), info.block), 1):
            chunk = payload[pos:pos + info.block]
            end = pos + len(chunk)
            if i % window and end < len(payload):
                request = frame(3, pos, chunk)
                if self.port.write(request) != len(request):
                    raise IOError('short block write')
                continue
            self.exchange(3, end, pos, chunk)
            if progress:
                progress(end, len(payload))
        self.exchange(5, len(payload))
        self.exchange(6 if activate else 8, len(payload) if activate else 0)


def update_single_slot(port, package):
    header, payload = package[:116], package[116:]
    if len(header) != 116 or not payload or struct.unpack_from('<I', header, 12)[0] != len(payload):
        raise ValueError('inconsistent package length')
    Client(port).upload(payload, board=struct.unpack_from('<I', header, 4)[0], metadata=header)
