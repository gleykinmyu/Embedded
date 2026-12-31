"""Measure Windows drive availability after exporting an ejected F407 SD LUN."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes as c
from ctypes import wintypes as w
import os
import subprocess
import threading
import time

from sd_bench import k, query, serial
from three_stress import identify

clock = time.perf_counter
k.DeviceIoControl.argtypes = [w.HANDLE, w.DWORD, w.LPVOID, w.DWORD, w.LPVOID,
                              w.DWORD, c.POINTER(w.DWORD), w.LPVOID]


def eject(letter):
    h = k.CreateFileW('\\\\.\\' + letter + ':', 0xc0000000, 3, None, 3, 0, None)
    if h == w.HANDLE(-1).value:
        raise c.WinError(c.get_last_error())
    try:
        for code in (0x90018, 0x90020, 0x2d4808):  # lock, dismount, eject
            if not k.DeviceIoControl(h, code, None, 0, None, 0, c.byref(w.DWORD()), None):
                raise c.WinError(c.get_last_error())
    finally:
        k.CloseHandle(h)


def wait_root(letter, start):
    root = letter + ':\\'
    name = c.create_unicode_buffer(128)
    while clock() - start < 180:
        if k.GetVolumeInformationW(root, name, len(name), None, None, None, None, 0):
            os.listdir(root)
            return name.value, round(clock() - start, 3)
        time.sleep(.05)
    raise TimeoutError('SD did not mount')


def read_volume(letter, gap, stop):
    count = 0
    with open('\\\\.\\' + letter + ':', 'rb', buffering=0) as f:
        while not stop.is_set():
            f.seek(0)
            if len(f.read(16384)) != 16384:
                raise IOError('short volume read')
            count += 1
            stop.wait(gap)
    return count


def measure(port, letters, gap, limit):
    for attempt in range(10):
        try:
            eject(letters[0])
            break
        except OSError as error:
            if attempt == 9 or error.winerror != 5:
                raise
            time.sleep(1)
    if not query(port, b'disk info sd').startswith(b'sd offline'):
        raise IOError('SD not released')
    stop = threading.Event()
    with ThreadPoolExecutor(3) as pool:
        try:
            jobs = [] if gap is None else [
                pool.submit(read_volume, letter, gap, stop) for letter in letters[1:]]
            time.sleep(1)
            print('before', query(port, b'sdio'), flush=True)
            if query(port, b'disk export sd') != b'OK':
                raise IOError('export failed')
            start = clock()
            root = pool.submit(wait_root, letters[0], start)
            while clock() - start < limit and not root.done():
                time.sleep(1)
                if int(clock() - start) % 10 == 0:
                    print(round(clock()-start, 2), query(port, b'sdio'), flush=True)
        finally:
            stop.set()
        print('peer reads', [f.result() for f in jobs], 'mounted', root.result(),
              query(port, b'sdio'), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('serial')
    parser.add_argument('drives', help='SD, NOR, RAM drive letters in order')
    parser.add_argument('--gap-ms', type=int, help='enable peer reads, zero for saturation')
    parser.add_argument('--limit', type=int, default=65, help='max seconds of peer traffic')
    parser.add_argument('--cycles', type=int, default=1)
    args = parser.parse_args()
    letters = args.drives.upper()
    gap = None if args.gap_ms is None else args.gap_ms / 1000
    if (gap is not None and gap < 0) or not 1 <= args.limit <= 120 or args.cycles < 1:
        parser.error('invalid gap, limit or cycles')
    port = identify(args.serial, letters)
    ids = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        f"(Get-Partition -DriveLetter {','.join(letters)}).DiskNumber"], text=True, timeout=90)
    if len(set(ids.split())) != 3:
        parser.error('requires independent LUNs: partitioned storage must be ejected as a group')
    with serial.Serial(port, 115200, timeout=4) as stream:
        if not query(stream, b'sdio').startswith(b'width='):
            parser.error('expected three-drive diagnostics')
        for i in range(args.cycles):
            measure(stream, letters, gap, args.limit)
            time.sleep(3)
