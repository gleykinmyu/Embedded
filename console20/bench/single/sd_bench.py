"""Windows SD bench. Only create a fresh file, or verify an earlier run by token."""
import argparse
import ctypes as c
from ctypes import wintypes as w
import hashlib
import mmap
from pathlib import Path
import re
import secrets
import subprocess
import threading
import time

import serial
from serial.tools import list_ports

k = c.WinDLL('kernel32', use_last_error=True)
k.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, w.LPVOID, w.DWORD, w.DWORD, w.HANDLE]
k.CreateFileW.restype = w.HANDLE
for func in (k.WriteFile, k.ReadFile):
    func.argtypes = [w.HANDLE, w.LPVOID, w.DWORD, c.POINTER(w.DWORD), w.LPVOID]
for func in (k.CloseHandle, k.FlushFileBuffers):
    func.argtypes = [w.HANDLE]


def transfer(path, payload, writing):
    # Aligned buffers and FILE_FLAG_NO_BUFFERING keep Windows caching out of the test.
    size = 65536
    with mmap.mmap(-1, size) as page:
        addr = c.addressof(c.c_char.from_buffer(page))
        count = w.DWORD()
        fn = k.WriteFile if writing else k.ReadFile
        # CREATE_NEW on write. Never truncate a pre-existing file.
        h = k.CreateFileW(str(path), 0x40000000 if writing else 0x80000000,
                          1, None, 1 if writing else 3, 0x20000000, None)
        if h == w.HANDLE(-1).value:
            raise c.WinError(c.get_last_error())
        try:
            for i in range(0, len(payload), size):
                block = payload[i:i+size]
                if writing:
                    page[:] = block
                if not fn(h, addr, size, c.byref(count), None):
                    raise c.WinError(c.get_last_error())
                if count.value != size or (not writing and page[:] != block):
                    raise IOError(f'bad data at {i}')
            if writing and not k.FlushFileBuffers(h):
                raise c.WinError(c.get_last_error())
        finally:
            k.CloseHandle(h)


def query(s, command):
    s.write(command + b'\n')
    reply = s.read_until(b'\r\n.\r\n', 128)
    if not reply.endswith(b'\r\n.\r\n'):
        raise IOError(reply)
    return reply[:-5]


def metrics(s):
    fields = dict(x.split(b'=') for x in query(s, b'cpu').split())
    return {k.decode(): int(v) for k, v in fields.items()}


def measure(s, name, action, size, hz):
    stop = threading.Event()
    samples, errors = [], []

    def monitor():
        period = 1 / hz
        while not stop.is_set():
            start = time.perf_counter()
            try:
                if query(s, b'info') != b'F407 SD writable':
                    raise IOError('bad console reply')
            except Exception as e:
                errors.append(e)
                break
            samples.append(time.perf_counter() - start)
            time.sleep(max(0, period - samples[-1]))

    worker = threading.Thread(target=monitor)
    before = metrics(s)
    if hz:
        worker.start()
    start = time.perf_counter()
    try:
        action()
        elapsed = time.perf_counter() - start
    finally:
        stop.set()
        if hz:
            worker.join()
    if errors or (hz and not samples):
        raise IOError(errors or 'no replies')
    after = metrics(s)
    delta = {key: (after[key] - value) & 0xffffffff for key, value in before.items()}
    cpu = 100 * (1 - delta['sleep'] / delta['us'])
    p95 = sorted(samples)[(95 * len(samples) - 1) // 100] if samples else 0
    print(f"{name} DMA={after['dma']} {elapsed:.3f}s {size / elapsed / 1024:.1f}KiB/s "
          f"CPU={cpu:.2f}% TIM2={delta['us']/1e6:.3f}s CDC={len(samples)} "
          f"p95={1000*p95:.2f}ms maxRTT={1000*max(samples,default=0):.2f}ms", flush=True)


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('serial')
    p.add_argument('drive')
    p.add_argument('--mib', type=int, choices=range(1, 17), default=4)
    p.add_argument('--hz', type=int, default=50)
    p.add_argument('--verify', help='verify a previous token and remove that exact test file')
    args = p.parse_args()
    if not re.fullmatch('[A-Za-z]', args.drive) or args.hz < 0:
        p.error('drive letter and nonnegative rate required')
    root = Path(args.drive + ':/')
    if k.GetDriveTypeW(str(root)) != 2:
        p.error('expected removable drive')
    # Match the disk to the CDC serial before any file creation or cleanup.
    letter = args.drive.upper()
    actual = subprocess.check_output([
        'powershell.exe', '-NoProfile', '-Command',
        f'(Get-Partition -DriveLetter {letter} | Get-Disk).SerialNumber'
    ], text=True, timeout=30).strip()
    if not actual or actual != args.serial:
        p.error('drive does not belong to this USB device')
    token = args.verify or secrets.token_hex(12)
    if not re.fullmatch('[a-f0-9]{24}', token):
        p.error('invalid token')
    path = root / f'F407-{token}.bin'
    size = args.mib * 1048576
    payload = hashlib.shake_256(token.encode()).digest(size)
    port, = [x.device for x in list_ports.comports()
             if (x.vid, x.pid, x.serial_number) == (0x483, 0x5721, args.serial)]
    with serial.Serial(port, 115200, timeout=3, write_timeout=3) as s:
        time.sleep(.25)
        if query(s, b'info') != b'F407 SD writable':
            raise IOError('wrong device or read-only')
        print(token, metrics(s), flush=True)
        if not args.verify:
            measure(s, 'idle', lambda: time.sleep(2), 0, 0)
            measure(s, 'COM', lambda: time.sleep(2), 0, args.hz)
            measure(s, 'write', lambda: transfer(path, payload, True), size, args.hz)
        if path.stat().st_size != size:
            raise IOError('wrong length')
        measure(s, 'read', lambda: transfer(path, payload, False), size, args.hz)
        if args.verify:
            path.unlink()
            print('verified and removed', token)
