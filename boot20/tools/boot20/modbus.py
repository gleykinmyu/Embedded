"""Map Compact frames to FC16 request and FC04 response registers."""
import struct


class ModbusPort:
    def __init__(self, bus, request, response, *, write_window=1):
        if not isinstance(write_window, int) or not 1 <= write_window <= 16:
            raise ValueError('write_window must be 1..16')
        self.write_window = write_window
        self.bus = bus
        self.request = request
        self.response = response

    def write(self, data):
        if not 9 <= len(data) <= 246:
            raise ValueError('invalid Compact frame size')
        padded = data + bytes(len(data) % 2)
        words = struct.unpack('>' + 'H' * (len(padded) // 2), padded)
        # Only replay an identical Write block. The manager checks offset and bytes.
        for attempt in range(3):
            try:
                self.bus.write(self.request, words)
                break
            except OSError:
                if data[1] != 3 or attempt == 2:
                    raise
        return len(data)

    def read(self, count):
        # FC04 returns the cached ACK. Never reissue Activate on a lost read.
        for attempt in range(3):
            try:
                raw = self.bus.read(self.response, (count + 1) // 2)
                break
            except OSError:
                if attempt == 2:
                    raise
        if len(raw) != count + count % 2 or (count % 2 and raw[-1]):
            raise IOError('invalid Compact response size or padding')
        return raw[:count]
