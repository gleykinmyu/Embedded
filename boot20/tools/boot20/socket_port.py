"""Compact over a connected blocking TCP or TLS socket owned by the caller."""


class SocketPort:
    def __init__(self, sock):
        self.socket = sock

    def write(self, data):
        self.socket.sendall(data)
        return len(data)

    def read(self, count):
        reply = bytearray()
        while len(reply) < count:
            try:
                chunk = self.socket.recv(count - len(reply))
            except TimeoutError as exc:
                raise ConnectionError("Compact socket timed out, reconnect before retry") from exc
            if not chunk:
                raise EOFError("Compact stream closed")
            reply.extend(chunk)
        return bytes(reply)
