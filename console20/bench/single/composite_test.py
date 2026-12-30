"""Run against the isolated F407 Composite bench. Writes files but does not eject."""
import argparse
import os
from pathlib import Path
from threading import Event, Thread
from time import perf_counter, sleep

import serial
from serial.tools import list_ports
from compact import frame


def check_uncached(path, expected, deadline, errors):
    # The exchange disk has finite append-only staging. Exercise the USB
    # read path repeatedly without wearing Flash or hitting the file cache.
    import ctypes as c
    import mmap
    from ctypes import wintypes as w
    k = c.WinDLL('kernel32', use_last_error=True)
    k.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, w.LPVOID,
                              w.DWORD, w.DWORD, w.HANDLE]
    k.CreateFileW.restype = w.HANDLE
    k.ReadFile.argtypes = [w.HANDLE, w.LPVOID, w.DWORD, c.POINTER(w.DWORD), w.LPVOID]
    k.CloseHandle.argtypes = [w.HANDLE]
    count = 0
    report = perf_counter() + 60
    # Unbuffered reads require sector multiples even for a short final block.
    request = (len(expected) + 4095) & ~4095
    with mmap.mmap(-1, request) as page:
        address = c.addressof(c.c_char.from_buffer(page))
        size = w.DWORD()
        while perf_counter() < deadline and not errors:
            # GENERIC_READ, share read, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING
            h = k.CreateFileW(str(path), 0x80000000, 1, None, 3, 0x20000000, None)
            if h == w.HANDLE(-1).value:
                raise c.WinError(c.get_last_error())
            try:
                if not k.ReadFile(h, address, request, c.byref(size), None):
                    raise c.WinError(c.get_last_error())
                if size.value != len(expected) or page[:size.value] != expected:
                    raise IOError('uncached read mismatch')
            finally:
                k.CloseHandle(h)
            count += 1
            if perf_counter() >= report:
                print(f'{count} verified uncached reads', flush=True)
                report += 60
    print(f'{count} verified uncached reads total')


def stress(port, root, package, seconds=0):
    done = Event()
    ready = Event()
    responses = 0
    worst = 0.0
    errors = []

    def monitor():
        nonlocal responses, worst
        try:
            with serial.Serial(port, 115200, timeout=2, write_timeout=2) as stream:
                sleep(.15)
                while not done.is_set():
                    cmd = 4 if responses else 1
                    start = perf_counter()
                    stream.write(frame(cmd))
                    response = stream.read(11 if cmd == 4 else 22)
                    if cmd == 1 and (len(response) != 22 or
                                     int.from_bytes(response[11:15], 'little') != 407):
                        raise IOError('Expected an F407 bootloader')
                    if response != frame(cmd | 128, 0, response[7:-2]) or response[7:9] != bytes(2):
                        raise IOError(response)
                    worst = max(worst, perf_counter() - start)
                    responses += 1
                    ready.set()
        except Exception as exc:
            errors.append(exc)
            ready.set()

    thread = Thread(target=monitor)
    thread.start()
    try:
        if not ready.wait(5) or errors:
            raise RuntimeError(errors or 'CDC timeout')
        start = responses
        for i in range(9):
            path = root / ('UPDATE.BIN' if i == 8 else 'TEST.BIN')
            data = package if i == 8 else os.urandom(4096)
            with path.open('xb' if i in (0, 8) else 'wb') as target:
                target.write(data)
                target.flush()
                os.fsync(target.fileno())
            if path.read_bytes() != data:
                raise IOError('file mismatch')
            if i == 7 and seconds:
                check_uncached(path, data, perf_counter() + seconds, errors)
        count = responses - start
    finally:
        done.set()
        thread.join()
    if errors or not count:
        raise RuntimeError(errors or 'no concurrent responses')
    print(f'{count} responses during file operations, max RTT {worst*1000:.2f} ms')


if __name__ == '__main__':
    import ctypes
    p = argparse.ArgumentParser()
    p.add_argument('drive', help='Windows drive letter')
    p.add_argument('serial', help='STM32 USB serial number')
    p.add_argument('package', type=Path)
    p.add_argument('--seconds', type=int, default=0, help='extra uncached read stress')
    args = p.parse_args()
    if args.seconds < 0:
        p.error("duration must be nonnegative")
    port, = [x.device for x in list_ports.comports()
             if (x.vid, x.pid, x.serial_number) == (0x483, 0x5721, args.serial)]
    root = Path(args.drive + ':/')
    label = ctypes.create_unicode_buffer(64)
    k = ctypes.windll.kernel32
    if (not k.GetVolumeInformationW(str(root), label, 64, None, None, None, None, 0)
            or label.value != 'F407UPDATE' or k.GetDriveTypeW(str(root)) != 2):
        p.error('expected removable F407UPDATE')
    stress(port, root, args.package.read_bytes(), args.seconds)
