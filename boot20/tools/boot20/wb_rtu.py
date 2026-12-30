"""Modbus RTU via the WB port/Load MQTT RPC. Use an isolated trusted control network."""
import json
import queue
import struct
import threading
import time
import uuid


def crc(data):
    value = 0xffff
    for b in data:
        value ^= b
        for _ in range(8):
            value = (value >> 1) ^ (0xa001 if value & 1 else 0)
    return value.to_bytes(2, "little")


class Wire:
    def __init__(self, host, bind="", port="/dev/ttyRS485-2", address=17, *, frame_timeout=20):
        import paho.mqtt.client as mqtt
        self.frame_timeout = frame_timeout
        self.address = address
        self.path = port
        self.client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
        self.topic = "/rpc/v1/wb-mqtt-serial/port/Load/" + uuid.uuid4().hex
        self.inbox = queue.Queue()
        self.client.on_message = lambda c, u, msg: self.inbox.put(msg.payload)
        self.ready = threading.Event()
        self.client.on_connect = self._connected
        self.client.on_disconnect = lambda *_: self.ready.clear()
        self.client.on_subscribe = self._subscribed
        self.client.connect(host, 1883, bind_address=bind)
        self.client.loop_start()
        self.id = 0

    def _connected(self, client, userdata, flags, reason, properties):
        self.ready.clear()
        if not reason.is_failure:
            client.subscribe(self.topic + "/reply")

    def _subscribed(self, client, userdata, mid, reasons, properties):
        if len(reasons) == 1 and not reasons[0].is_failure:
            self.ready.set()

    def close(self):
        try:
            self.client.disconnect()
        finally:
            self.client.loop_stop()

    def exchange(self, pdu, size):
        data = bytes([self.address]) + pdu
        self.id += 1
        params = dict(path=self.path, baud_rate=115200, parity="N", data_bits=8, stop_bits=2,
                      response_timeout=750, frame_timeout=self.frame_timeout, total_timeout=2500,
                      msg=(data + crc(data)).hex(), format="HEX", response_size=size)
        # A clean MQTT session loses its subscriptions on every reconnect.
        # Never replay a possibly delivered RPC, especially Activate.
        if not self.ready.wait(4):
            raise TimeoutError("WB reply subscription unavailable")
        result = self.client.publish(self.topic, json.dumps(dict(id=self.id, params=params)))
        if result.rc:
            raise IOError("WB RPC publish failed")
        # A late reply from a previous request must not renew the current deadline.
        deadline = time.monotonic() + 4
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError("WB RPC timeout")
            try:
                reply = json.loads(self.inbox.get(timeout=remaining))
            except queue.Empty:
                raise TimeoutError("WB RPC timeout") from None
            if reply["id"] == self.id:
                break
        if reply.get("error"):
            raise IOError(str(reply["error"]))
        raw = bytes.fromhex(reply["result"]["response"])
        if len(raw) != size or raw[:2] != data[:2] or crc(raw[:-2]) != raw[-2:]:
            raise IOError("Unexpected response " + raw.hex())
        return raw[2:-2]

    def read(self, reg, count):
        data = self.exchange(struct.pack(">BHH", 4, reg, count), 5 + 2 * count)
        if data[0] != 2 * count:
            raise IOError("Unexpected byte count")
        return data[1:]

    def write(self, reg, words):
        prefix = struct.pack(">BHH", 16, reg, len(words))
        payload = struct.pack(">B" + "H" * len(words), 2 * len(words), *words)
        if self.exchange(prefix + payload, 8) != prefix[1:]:
            raise IOError("Write failed")
