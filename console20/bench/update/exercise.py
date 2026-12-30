"""Exercise the SRAM-only trial receiver. Requires pyserial."""
import argparse
from pathlib import Path
import time
import serial
from serial.tools import list_ports

parser = argparse.ArgumentParser()
parser.add_argument('image', type=Path)
parser.add_argument('--serial', required=True)
parser.add_argument('--attempts', type=int, default=3)
parser.add_argument('--watchdog', action='store_true')
args = parser.parse_args()
data = args.image.read_bytes()


def open_port():
    for _ in range(50):
        ports = [p.device for p in list_ports.comports()
                 if p.serial_number == args.serial and (p.vid,p.pid) == (0x0483,0x5740)]
        if len(ports) == 1:
            try:
                port = serial.Serial(ports[0], 115200, timeout=5, write_timeout=5)
                time.sleep(.15)
                return port
            except serial.SerialException:
                pass
        time.sleep(.1)
    raise RuntimeError('board unavailable')


def exchange(port, request, expected):
    if port.write(request) != len(request):
        raise RuntimeError('short write')
    reply = port.read_until(b'\n')
    if reply != expected:
        raise RuntimeError((expected,reply))


with open_port() as port:
    exchange(port,b'?',b'RAM-TRIAL 1\n')
    exchange(port,b'U',b'READY\n')
    exchange(port,data[:1031],b'TIMEOUT\n')
    print('PASS timeout')
    exchange(port,b'U',b'READY\n')
    port.write(data[:513])
    time.sleep(.1)
time.sleep(.3)
with open_port() as port:
    exchange(port,b'?',b'RAM-TRIAL 1\n')
    print('PASS interrupted session')
    for n in range(args.attempts):
        for index in [4,20,512+17,len(data)-1]:
            bad = bytearray(data)
            bad[index] ^= 1
            exchange(port,b'U',b'READY\n')
            exchange(port,bad,b'REJECTED\n')
        print('PASS bad address, version, payload, signature',n+1)
    start = time.monotonic()
    exchange(port,b'W' if args.watchdog else b'U',b'READY\n')
    exchange(port,data,b'VERIFIED\n')
    print('PASS verified',len(data),'bytes in',round(time.monotonic()-start,3),'s')
time.sleep(2)
with open_port() as port:
    port.write(b'info\n')
    info = port.read_until(b'\r\n.\r\n')
    print(info)
    if info != b'F407 RAM bench synthetic v3.2\r\n.\r\n':
        raise RuntimeError('RAM app not running')
print('PASS RAM handoff')

if args.watchdog:
    time.sleep(12)
    with open_port() as port:
        port.write(b'info\n')
        if port.read_until(b'\r\n.\r\n') != b'F407 FLASH bench synthetic v3.2\r\n.\r\n':
            raise RuntimeError('expected fallback to Flash')
    print('PASS automatic fallback to Flash')
