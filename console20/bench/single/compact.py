"""Compact v1 stop-and-wait client. No automatic restart of destructive Begin."""
import binascii
import struct


def frame(command, offset=0, body=b''):
    data = struct.pack('<BBIB', 0xa5, command, offset, len(body)) + body
    return data + struct.pack('<H', binascii.crc_hqx(data, 0xffff))


def update(port, package):
    header, payload = package[:116], package[116:]
    if len(header) != 116 or not payload or struct.unpack_from('<I', header, 12)[0] != len(payload):
        raise ValueError('inconsistent package length')

    def exchange(cmd, expected, offset=0, body=b''):
        request = frame(cmd, offset, body)
        for attempt in range(3):
            if port.write(request) != len(request):
                raise IOError('short write')
            reply = port.read(22 if cmd == 1 else 11)
            if not reply and cmd in (1, 3, 5) and attempt < 2:
                continue
            actual = int.from_bytes(reply[2:6], 'little')
            if len(reply) != (22 if cmd == 1 else 11) or reply != frame(cmd | 128, actual, reply[7:-2]):
                raise IOError(('invalid acknowledgement', cmd, reply))
            if reply[7] == 5 and cmd == 2 and reply[8]:
                raise BlockingIOError('another update session owns the device')
            if reply[7]:
                raise IOError(('device status', cmd, reply[7]))
            if cmd == 1 and reply[8]:
                raise BlockingIOError(f'update already active at offset {actual}')
            if actual != expected:
                raise IOError(('unexpected offset', cmd, actual, expected))
            return reply[8:-2]

    state, version, block, board, capacity, flags = struct.unpack('<BBBIIB', exchange(1, 0))
    if state or version != 1 or not block or board != struct.unpack_from('<I', header, 4)[0] or len(payload) > capacity:
        raise ValueError('device or image mismatch')
    exchange(2, 0, len(payload), header)
    for pos in range(0, len(payload), block):
        chunk = payload[pos:pos+block]
        exchange(3, pos+len(chunk), pos, chunk)
    exchange(5, len(payload))
    exchange(6, len(payload))
