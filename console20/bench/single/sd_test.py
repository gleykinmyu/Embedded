"""Read-only F407 RAM bench test. Windows, pyserial, one file on the exported SD."""
import argparse
from pathlib import Path
from threading import Event, Thread
from time import perf_counter, sleep

import serial
from serial.tools import list_ports
from composite_test import check_uncached


def run(port, path, seconds):
    if not 0 < path.stat().st_size <= 1024 * 1024:
        raise ValueError('select a non-empty file up to 1 MiB')
    expected = path.read_bytes()
    ready, done = Event(), Event()
    errors = []
    replies = 0
    worst = 0.0

    def monitor():
        nonlocal replies, worst
        try:
            with serial.Serial(port, 115200, timeout=2, write_timeout=2) as stream:
                sleep(.2)
                while not done.is_set():
                    start = perf_counter()
                    stream.write(b'info\n')
                    reply = stream.read_until(b'\r\n.\r\n', 80)
                    if reply != b'F407 SD read-only\r\n.\r\n':
                        raise IOError('CDC reply mismatch')
                    worst = max(worst, perf_counter() - start)
                    replies += 1
                    ready.set()
        except Exception as exc:
            errors.append(exc)
            ready.set()

    worker = Thread(target=monitor)
    worker.start()
    try:
        if not ready.wait(5) or errors:
            raise RuntimeError(errors or 'CDC timeout')
        start = replies
        check_uncached(path, expected, perf_counter() + seconds, errors)
        count = replies - start
    finally:
        done.set()
        worker.join()
    if errors or not count:
        raise RuntimeError(errors or 'no concurrent replies')
    print(f'{count} CDC replies, max RTT {worst * 1000:.2f} ms, file size {len(expected)}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('serial')
    parser.add_argument('file', type=Path)
    parser.add_argument('--seconds', type=int, default=60)
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error('positive duration required')
    port, = [x.device for x in list_ports.comports()
             if (x.vid, x.pid, x.serial_number) == (0x483, 0x5721, args.serial)]
    run(port, args.file, args.seconds)
