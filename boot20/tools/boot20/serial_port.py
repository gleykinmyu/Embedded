"""Compact serial port for boards sharing a UART with ASCII diagnostics."""
import time


class SerialPort:
    def __init__(self, name, baud=115200, timeout=3, *, on_noise=None):
        import serial
        self.stream = serial.Serial(None, baud, timeout=0.1, write_timeout=timeout)
        self.stream.port = name
        self.stream.dtr = self.stream.rts = False
        self.stream.open()
        self.timeout = timeout
        self.on_noise = on_noise

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.stream.close()

    def write(self, data):
        return self.stream.write(data)

    def read(self, count):
        deadline = time.monotonic() + self.timeout
        reply = bytearray()
        while len(reply) < count and time.monotonic() < deadline:
            chunk = self.stream.read(count - len(reply))
            if not reply:
                start = chunk.find(b'\xa5')
                if chunk and start != 0 and self.on_noise:
                    self.on_noise(chunk if start < 0 else chunk[:start])
                if start < 0:
                    continue
                chunk = chunk[start:]
            reply.extend(chunk)
        return bytes(reply)
