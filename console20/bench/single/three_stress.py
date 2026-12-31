"""Windows CDC + three-LUN stress. Only touch newly created, exclusive test files."""
import argparse
import ctypes as c
from ctypes import wintypes as w
from concurrent.futures import ThreadPoolExecutor
import hashlib
import mmap
from pathlib import Path
import re
import secrets
import subprocess
import threading
import time

from sd_bench import k, list_ports, metrics, query, serial, transfer as file_transfer

k.SetFilePointerEx.argtypes = [w.HANDLE, c.c_longlong, w.LPVOID, w.DWORD]
clock = time.perf_counter


def counters(port):
    fields = dict(item.split(b'=') for item in query(port, b'sdio').split())
    return tuple(int(fields[key]) for key in (b'reads', b'writes', b'retries'))


def idle_read(port, letter, seconds):
    path = Path(letter + ':/I' + secrets.token_hex(3) + '.BIN')
    data = secrets.token_bytes(65536)
    retries = counters(port)[2]
    print('idle probe', path, flush=True)
    file_transfer(path, data, True)
    # Closing a new FAT file can queue delayed metadata writes on Windows.
    # Let them drain before arming the receiver with the last read.
    last = counters(port)
    for _ in range(10):
        time.sleep(3)
        current = counters(port)
        if current == last:
            break
        last = current
    else:
        raise RuntimeError('SD did not become idle')
    file_transfer(path, data, False)
    before = counters(port)
    print('SD idle seconds', seconds, 'reads/writes/retries', before, flush=True)
    time.sleep(seconds)
    if counters(port) != before:
        raise RuntimeError('SD activity during idle interval, repeat with background I/O disabled')
    file_transfer(path, data, False)
    after = counters(port)
    if after[0] <= before[0] or after[2] != retries:
        raise IOError(f'expected physical SD read without recovery: {before} -> {after}')
    path.unlink()
    print('SD resumed', after, flush=True)
    return retries


def run(port, drives, seconds, gap_ms):
    token = secrets.token_hex(3)
    stop = threading.Event()
    stats = {letter: [0, 0] for letter in drives}
    delays = []
    saturated = gap_ms == 0
    start = clock()
    deadline = start + seconds
    last = dict.fromkeys(drives, start)
    worst = dict.fromkeys(drives, 0.0)

    def disk(letter, size, period):
        # NO_BUFFERING, WRITE_THROUGH and CREATE_NEW. No sharing during the run.
        path = Path(letter + ':/T' + token + '.BIN')
        h = k.CreateFileW(str(path), 0xc0000000, 0, None, 1, 0xa0000000, None)
        if h == w.HANDLE(-1).value:
            raise c.WinError(c.get_last_error())
        count = w.DWORD()
        reads, writes = 0, 0
        next_write = 0
        data = None
        # Rotate contiguous writes on NOR instead of throttling them.
        slots = 16 if saturated and letter == drives[1] else 1
        expected = bytearray()
        offset = 0
        try:
            with mmap.mmap(-1, size) as page:
                addr = c.addressof(c.c_char.from_buffer(page))

                def transfer(fn):
                    if not k.SetFilePointerEx(h, offset, None, 0) or not fn(h, addr, size, c.byref(count), None):
                        raise c.WinError(c.get_last_error())
                    if count.value != size:
                        raise IOError(f'{path} short transfer: {count.value}')

                while not stop.is_set() and clock() < deadline:
                    if clock() >= next_write:
                        data = hashlib.shake_256(f'{letter}-{token}-{writes}'.encode()).digest(size)
                        offset = (writes % slots) * size
                        expected[offset:offset + size] = data
                        page[:] = data
                        transfer(k.WriteFile)
                        if not k.FlushFileBuffers(h):
                            raise c.WinError(c.get_last_error())
                        writes += 1
                        next_write = clock() + period
                    page[:] = bytes(size)
                    transfer(k.ReadFile)
                    if page[:] != data:
                        raise IOError(f'{path} mismatch on read {reads}')
                    reads += 1
                    now = clock()
                    worst[letter] = max(worst[letter], now - last[letter])
                    last[letter] = now
                    stats[letter] = [reads, writes]
                    # One BOT pipe: a continuous backlog on two drives can
                    # starve the third in the Windows host queue.
                    if gap_ms and letter != drives[0]:
                        stop.wait(gap_ms / 1000)
        finally:
            k.CloseHandle(h)
        if not reads or path.read_bytes() != expected:
            raise IOError(f'{path} failed final verification')
        path.unlink()

    def monitor():
        next_report = start
        while not stop.is_set() and clock() < deadline:
            t = clock()
            if query(port, b'info') != b'F407 SD writable':
                raise IOError('unexpected CDC response')
            delays.append((clock() - t) * 1000)
            if t >= next_report:
                print(round(t-start), stats, len(delays), round(max(delays), 2),
                      query(port, b'sdio').decode(), flush=True)
                next_report = t + 30
            if not saturated:
                stop.wait(.01)

    def guarded(fn, *args):
        try:
            fn(*args)
        except BaseException:
            stop.set()
            raise

    print('token', token, metrics(port), query(port, b'sdio'), flush=True)
    with ThreadPoolExecutor(4) as pool:
        jobs = [pool.submit(guarded, monitor)]
        # Bound erase cycles on NOR while continuously verifying reads.
        periods = (0, 0, 0) if saturated else (0, 15, 0)
        for letter, size, period in zip(drives, (131072, 16384, 16384), periods):
            jobs.append(pool.submit(guarded, disk, letter, size, period))
        for job in jobs:
            job.result()
    print('worst seconds between checks', worst, flush=True)
    if max(worst.values()) > 30:
        raise TimeoutError('drive stalled for >30 seconds')
    delays.sort()
    print('PASS', round(clock()-start, 2), stats, len(delays), 'p95/max ms',
          delays[int(.95*len(delays))], delays[-1], metrics(port), query(port, b'sdio'))


def identify(serial_number, letters):
    if not re.fullmatch('[A-Z]{3}', letters):
        raise ValueError('expected SD, NOR, RAM drive letters')
    port, = [p.device for p in list_ports.comports() if
             (p.vid, p.pid, p.serial_number) == (0x483, 0x5721, serial_number)]
    if len(set(letters)) != 3:
        raise ValueError('duplicate drive')
    grouped = None
    for i, letter in enumerate(letters):
        info = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
            f'$p=Get-Partition -DriveLetter {letter}; ($p|Get-Disk).SerialNumber; $p.PartitionNumber; $p.Size'],
            text=True, timeout=90).splitlines()
        actual, part, size = (s.strip() for s in info)
        if grouped is None:
            grouped = actual == serial_number
        ok = (actual == serial_number and int(part) == i + 1 if grouped
              else actual == serial_number[:-1]+str(i))
        if not ok or k.GetDriveTypeW(letter+':/') != 2 or (i and int(size) != (393216,81920)[i-1]):
            raise ValueError(f'{letter} is not the selected removable volume')
    return port


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('serial')
    parser.add_argument('drives', help='drive letters in SD, NOR, RAM order, e.g. DEF')
    parser.add_argument('--gap-ms', type=int, default=50, help='pause after NOR/RAM checks, 0 for saturation')
    parser.add_argument('--seconds', type=int, default=900)
    parser.add_argument('--idle-seconds', type=int, default=0,
                        help='verify an uncached SD read after idle before starting load')
    args = parser.parse_args()
    letters = args.drives.upper()
    if args.seconds < 1 or args.gap_ms < 0 or args.idle_seconds < 0:
        parser.error('invalid duration or gap')
    port = identify(args.serial, letters)
    with serial.Serial(port, 115200, timeout=3, write_timeout=3) as stream:
        if query(stream, b'info') != b'F407 SD writable':
            parser.error('wrong device')
        if args.idle_seconds:
            retries = idle_read(stream, letters[0], args.idle_seconds)
        run(stream, letters, args.seconds, args.gap_ms)
        if args.idle_seconds and counters(stream)[2] != retries:
            raise IOError('SD recovery during load')
