"""Run against the isolated F407 Composite bench. Writes files but does not eject."""
import argparse
import os
from pathlib import Path
from threading import Event, Thread
from time import perf_counter, sleep

import serial
from serial.tools import list_ports
from compact import frame


def stress(port, root, package):
    done = Event()
    ready = Event()
    samples = []
    errors = []

    def monitor():
        try:
            with serial.Serial(port, 115200, timeout=2, write_timeout=2) as stream:
                sleep(.15)
                while not done.is_set():
                    cmd = 4 if samples else 1
                    start = perf_counter()
                    stream.write(frame(cmd))
                    response = stream.read(11 if cmd == 4 else 22)
                    if cmd == 1 and (len(response) != 22 or
                                     int.from_bytes(response[11:15], 'little') != 407):
                        raise IOError('Expected an F407 bootloader')
                    if response != frame(cmd | 128, 0, response[7:-2]) or response[7:9] != bytes(2):
                        raise IOError(response)
                    samples.append(perf_counter() - start)
                    ready.set()
        except Exception as exc:
            errors.append(exc)
            ready.set()

    thread = Thread(target=monitor)
    thread.start()
    try:
        if not ready.wait(5) or errors:
            raise RuntimeError(errors or 'CDC timeout')
        start = len(samples)
        for i in range(9):
            path = root / ('UPDATE.BIN' if i == 8 else 'TEST.BIN')
            data = package if i == 8 else os.urandom(4096)
            with path.open('xb' if i in (0, 8) else 'wb') as target:
                target.write(data)
                target.flush()
                os.fsync(target.fileno())
            if path.read_bytes() != data:
                raise IOError('file mismatch')
        count = len(samples) - start
    finally:
        done.set()
        thread.join()
    if errors or not count:
        raise RuntimeError(errors or 'no concurrent responses')
    print(f'{count} responses during file operations, max RTT {max(samples)*1000:.2f} ms')


if __name__ == '__main__':
    import ctypes
    p = argparse.ArgumentParser()
    p.add_argument('drive', help='Windows drive letter')
    p.add_argument('serial', help='STM32 USB serial number')
    p.add_argument('package', type=Path)
    args = p.parse_args()
    port, = [x.device for x in list_ports.comports()
             if (x.vid, x.pid, x.serial_number) == (0x483, 0x5721, args.serial)]
    root = Path(args.drive + ':/')
    label = ctypes.create_unicode_buffer(64)
    k = ctypes.windll.kernel32
    if (not k.GetVolumeInformationW(str(root), label, 64, None, None, None, None, 0)
            or label.value != 'F407UPDATE' or k.GetDriveTypeW(str(root)) != 2):
        p.error('expected removable F407UPDATE')
    stress(port, root, args.package.read_bytes())
