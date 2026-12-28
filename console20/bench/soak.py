"""Exercise delayed CDC reads on the synthetic F407 bench using pyserial."""
import argparse
import re
import time
from concurrent.futures import ThreadPoolExecutor

import serial
from serial.tools import list_ports

END = b"\r\n.\r\n"
STATS = re.compile(
    rb"calls=(\d+) bad=(\d+) long=(\d+) full=(\d+) lost=(\d+) errors=(\d+) "
    rb"peak=(\d+) line=(\d+) blocked=(\d+) aborted=(\d+)"
)


def require(ok, detail):
    if not ok:
        raise RuntimeError(detail)


def run(port, pool, seconds, image):
    time.sleep(.12)
    expected = f"F407 {image} bench synthetic v3.1".encode() + END

    def identify():
        port.write(b"info\n")
        reply = port.read_until(END)
        require(reply == expected, reply)
        print(reply)

    identify()
    previous = None
    for name, fraction, sizes, delays in [
        ("regression", .5, [64], [40]),
        ("variable", .3, [64, 128, 256, 512], [1, 10, 40, 80, 120, 300, 1000]),
        ("continuous", .2, [64], [0]),
    ]:
        start = time.monotonic()
        report = start + 30
        batches = replies = total = pending = 0
        while time.monotonic() - start < seconds * fraction:
            count = sizes[batches % len(sizes)]
            delay = delays[batches % len(delays)]
            request = b"stats\n" * count
            write = pool.submit(port.write, request)
            if delay:
                time.sleep(delay / 1000)
                if not write.done():
                    pending += 1
                    if name == "regression":
                        time.sleep(.08)
            data = bytearray()
            while data.count(END) < count:
                part = port.read(max(1, port.in_waiting))
                require(part, (name, batches, previous, len(data), data[-160:]))
                data.extend(part)
            require(write.result() == len(request), "short write")
            rows = data.split(END)
            require(len(rows) == count + 1 and not rows[-1], data[-160:])
            for row in rows[:-1]:
                match = STATS.fullmatch(row)
                require(match, row)
                fields = list(map(int, match.groups()))
                require(previous is None or fields[0] == previous + 1, (previous, row))
                require(not any(fields[1:6]) and not fields[9], row)
                previous = fields[0]
            batches += 1
            replies += count
            total += len(data)
            now = time.monotonic()
            if now >= report or now - start >= seconds * fraction:
                print(name, round(now-start, 2), batches, replies, total, pending, row)
                report = now + 30
    identify()
    print("PASS")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", required=True)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--seconds", type=int, default=600)
    parser.add_argument("--flash", action="store_true")
    args = parser.parse_args()
    require(args.seconds > 0, "invalid duration")
    require(any(p.device == args.port and p.serial_number == args.serial and
                (p.vid, p.pid) == (0x0483, 0x5740) for p in list_ports.comports()),
            "wrong board")
    with serial.Serial(args.port, 115200, timeout=3, write_timeout=8) as device, \
            ThreadPoolExecutor(1) as worker:
        run(device, worker, args.seconds, "FLASH" if args.flash else "RAM")
