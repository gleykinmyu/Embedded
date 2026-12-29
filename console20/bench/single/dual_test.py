"""Destructive F407 bench test. Start inside the boot window with a matching signed package."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from threading import Barrier
from time import monotonic, sleep

import serial
from serial.tools import list_ports

from compact import frame, update


def open_port(pid, serial_number):
    device, = [p.device for p in list_ports.comports()
               if (p.vid, p.pid, p.serial_number) == (0x0483, pid, serial_number)]
    return serial.Serial(device, 115200, timeout=4, write_timeout=4)


def exchange(port, cmd, offset=0, data=b'', gate=None):
    packet = frame(cmd, offset, data)
    if gate:
        gate.wait(timeout=2)
    port.write(packet)
    length = 22 if cmd == 1 else 11
    reply = port.read(length)
    pos = int.from_bytes(reply[2:6], 'little')
    if len(reply) != length or reply != frame(cmd | 128, pos, reply[7:-2]):
        raise IOError((port.port, cmd, reply))
    return reply[7], pos, reply[8]


def check(actual, expected):
    if actual != expected:
        raise RuntimeError((actual, expected))


def inject_framing_error(uart):
    # A zero at half baud holds RX low through the receiver's stop bit.
    try:
        uart.baudrate = 57600
        uart.write(b'\x00')
        uart.flush()
        sleep(.1)
    finally:
        uart.baudrate = 115200
    sleep(.1)


def test(usb, uart, package, line_fault=False):
    header, image = package[:116], package[116:]
    if len(image) < 128 or len(image) != int.from_bytes(header[12:16], 'little'):
        raise ValueError('invalid bench package')
    for port in (usb, uart):
        check(exchange(port, 1), (0, 0, 0))
        port.write(b'\x00' + frame(1) * 3)
        for _ in range(3):
            reply = port.read(22)
            check(reply, frame(129, 0, reply[7:-2]))
            check(reply[19] & 4, 4)
    gate = Barrier(2)
    with ThreadPoolExecutor(2) as pool:
        futures = [pool.submit(exchange, port, 2, len(image), header, gate) for port in (usb, uart)]
        results = [job.result() for job in futures]
    print('Concurrent Begin (USB, UART)', results)
    check(sorted(results), [(0, 0, 1), (5, 0, 1)])
    check(exchange((usb, uart)[results.index((0, 0, 1))], 7), (0, 0, 0))

    for owner, peer in ((usb, uart), (uart, usb)):
        check(exchange(owner, 2, len(image), header), (0, 0, 1))
        check(exchange(owner, 3, 0, image[:128]), (0, 128, 1))
        owner.write(frame(3, 128, image[128:256])[:13])
        sleep(.4)
        check(exchange(owner, 4), (0, 128, 1))
        try:
            update(peer, package)
        except BlockingIOError:
            pass
        else:
            raise RuntimeError('busy device accepted second updater')
        for cmd, offset, body in [(2, len(image), header), (3, 128, image[128:256]),
                                  (5, 0, b''), (6, 0, b''), (7, 0, b''), (8, 0, b'')]:
            check(exchange(peer, cmd, offset, body), (5, 128, 1))
        check(exchange(owner, 4), (0, 128, 1))
        if line_fault:
            inject_framing_error(uart)
            expected = (0, 0, 0) if owner is uart else (0, 128, 1)
            check(exchange(usb, 4), expected)
            check(exchange(uart, 4), expected)
            print('UART fault recovery OK with owner', owner.port)
        if not line_fault or owner is usb:
            check(exchange(owner, 7), (0, 0, 0))
        print(owner.port, 'ownership OK')

    start = monotonic()
    update(uart, package)
    print('UART install through Activate ACK, seconds', round(monotonic() - start, 3))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('package', type=Path)
    parser.add_argument('--usb', required=True, help='USB CDC serial number')
    parser.add_argument('--probe', required=True, help='ST-Link VCP serial number')
    parser.add_argument('--line-fault', action='store_true', help='inject a UART framing error')
    args = parser.parse_args()
    with open_port(0x5740, args.usb) as usb, open_port(0x3752, args.probe) as uart:
        sleep(.1)
        test(usb, uart, args.package.read_bytes(), args.line_fault)
