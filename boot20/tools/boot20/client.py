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


def select_compression(info, payload, metadata, mode, reserved=0):
    """Choose the smallest supported payload including the codec prefix."""
    if mode not in ('auto', 'none', 'zlib', 'heatshrink'):
        raise ValueError('Unknown compression mode')
    best = ('none', payload, metadata)
    room = max(116, info.block) - len(metadata) - reserved
    profile = (info.flags >> 4) & 3
    for codec in ('zlib', 'heatshrink'):
        if mode not in ('auto', codec):
            continue
        supported = (info.flags & 8 and room >= 8) if codec == 'zlib' else (profile and room >= 10)
        if not supported:
            if mode == 'auto':
                continue
            raise ValueError(f'Unsupported {codec} or insufficient Compact metadata space')
        if codec == 'zlib':
            import zlib
            packed = zlib.compress(payload, 9)
            prefix = struct.pack('<4sI', b'ZL01', len(payload))
        else:
            try:
                import heatshrink2
            except ImportError as exc:
                if mode == 'auto':
                    continue
                raise RuntimeError('Install heatshrink2 for Heatshrink OTA') from exc
            w = profile + 7
            lookahead = 4 if w == 10 else 3
            packed = heatshrink2.compress(payload, window_sz2=w, lookahead_sz2=lookahead)
            prefix = struct.pack('<4sIBB', b'HS01', len(payload), w, lookahead)
        if mode != 'auto' and len(packed) >= len(payload):
            raise ValueError('Compression would not reduce transfer size')
        if mode != 'auto' or len(packed) + len(prefix) + len(metadata) < len(best[1]) + len(best[2]):
            best = (codec, packed, prefix + metadata)
    return best


class SessionLost(IOError):
    """A valid Write reply reported an idle manager and zero progress."""

    def __init__(self, offset):
        self.offset = offset
        super().__init__(f'Write at byte {offset}: update session lost (AccessDenied, idle, offset 0)')


# Compact v1 state after successful state-changing requests.
_SUCCESS_STATE = {2: 1, 3: 1, 5: 2, 6: 3, 7: 0, 8: 0, 9: 1, 10: 1}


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
            if reply[7] == 5 and cmd in (2, 9) and reply[8]:
                raise BlockingIOError('another update session owns the device')
            if cmd == 3 and reply[7] == 5 and reply[8] == 0 and actual == 0:
                raise SessionLost(offset)
            # Bad wire CRC leaves the manager receiving at the same offset.
            # Backend DataError tears the session down and must never be retried.
            if (cmd == 3 and reply[7:9] == bytes((6, 1)) and actual == offset
                    and attempt < 2):
                continue
            if reply[7]:
                raise IOError(('device status', cmd, reply[7]))
            if reply[8] > 3 or reply[8] != _SUCCESS_STATE.get(cmd, reply[8]):
                raise IOError(('unexpected state', cmd, reply[8]))
            if expected is not None and actual != expected:
                raise IOError(('unexpected offset', cmd, actual, expected))
            return actual, reply[8], reply[9:-2]

    def info(self):
        offset, state, data = self.exchange(1)
        if state or offset:
            raise BlockingIOError(f'update already active at offset {offset}')
        return Info(*struct.unpack('<BBIIB', data))

    def progress(self):
        offset, state, _ = self.exchange(4)
        return offset, state

    def upload(self, payload, *, board, metadata=b'', activate=True, progress=None,
               compress=False, heatshrink=False, compression=None, on_selected=None,
               restart_on_loss=False, on_restart=None, resume=False, resume_identity=None,
               on_resume=None):
        receiving = False
        if resume:
            offset, state, raw = self.exchange(1)
            info = Info(*struct.unpack('<BBIIB', raw))
            if not info.flags & 64:
                raise ValueError('Target does not support Resume')
            if state not in (0, 1) or (not state and offset):
                raise BlockingIOError('Update cannot be resumed in this state')
            receiving = state == 1
        else:
            info = self.info()
        reserved = 12 if resume else 0
        if (info.version != 1 or info.board != board or not info.block or
                not 0 < len(payload) <= info.capacity or len(metadata) + reserved > max(116, info.block)):
            raise ValueError('device or image mismatch')
        if sum((bool(compress), bool(heatshrink), compression is not None)) > 1:
            raise ValueError('Choose one compression option')
        if compression is None:
            compression = 'zlib' if compress else 'heatshrink' if heatshrink else 'none'
        original = len(payload)
        identity = metadata if resume_identity is None else resume_identity
        codec, payload, metadata = select_compression(info, payload, metadata, compression, reserved)
        tag = b''
        if resume:
            import hashlib
            digest = hashlib.sha256(struct.pack('<III', board, original, len(identity)))
            digest.update(identity)
            digest.update(codec.encode('ascii'))
            digest.update(payload)
            tag = digest.digest()[:12]
        if on_selected:
            on_selected(codec, original, len(payload))
        start = 0
        if receiving:
            start, state, _ = self.exchange(10, offset, len(payload), tag)
            if state != 1 or start > len(payload) or (start != len(payload) and start % info.block):
                raise IOError('Invalid Resume position')
            if on_resume:
                on_resume(start, len(payload))
        try:
            self._transfer(info, payload, metadata, activate, progress, tag, start if receiving else None)
        except SessionLost as lost:
            # Only a new transaction on an idle target. Never replay an ambiguous
            # Begin/Activate or take over a transfer that is still in progress.
            if not restart_on_loss or self.info() != info:
                raise
            if on_restart:
                on_restart(lost)
            self._transfer(info, payload, metadata, activate, progress, tag)

    def _transfer(self, info, payload, metadata, activate, progress, tag, start=None):
        if start is None:
            self.exchange(9 if tag else 2, 0, len(payload), tag + metadata)
            start = 0
        # Only a register mailbox can replace an unread ACK. Every FC16 is
        # checked. The cumulative offset must match before the next window.
        window = getattr(self.port, 'write_window', 1)
        for i, pos in enumerate(range(start, len(payload), info.block), 1):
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


def update_single_slot(port, package, *, compression='auto', resume=False):
    header, payload = package[:116], package[116:]
    if len(header) != 116 or not payload or struct.unpack_from('<I', header, 12)[0] != len(payload):
        raise ValueError('inconsistent package length')
    Client(port).upload(payload, board=struct.unpack_from('<I', header, 4)[0], metadata=header,
                        compression=compression, resume=resume)
