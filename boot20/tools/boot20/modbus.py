"""Map Compact frames to FC16 request and FC04 response registers."""
import struct


class ModbusPort:
    def __init__(self, bus, request, response):
        self.bus = bus
        self.request = request
        self.response = response

    def write(self, data):
        if not 9 <= len(data) <= 246:
            raise ValueError('invalid Compact frame size')
        padded = data + bytes(len(data) % 2)
        self.bus.write(self.request, struct.unpack('>' + 'H' * (len(padded) // 2), padded))
        return len(data)

    def read(self, count):
        raw = self.bus.read(self.response, (count + 1) // 2)
        if len(raw) != count + count % 2 or (count % 2 and raw[-1]):
            raise IOError('invalid Compact response size or padding')
        return raw[:count]
