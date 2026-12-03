#!/usr/bin/env python3
"""RS-422 bus log capture on COM while issuing read-only diagnostic GETs."""

from __future__ import annotations

import argparse
import os
import re
import sys
import threading
import time
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from test_http_api import Client, Reply, TIMEOUT_S, allow_login, open_operator

OUT_PATH = ROOT / "build" / "hw" / "h1_bus_capture.txt"

ANSI_RE = re.compile(r"\x1b\[[0-9?0-9;]*[ -/]*[@-~]")
CCAM_RE = re.compile(r"I\s+\((\d+)\)\s+ccam:\s+(TX|RX)\s+len=(\d+)\s+(.*)$")
POLL_PAYLOAD_RE = re.compile(r"#O|GZ", re.I)

REQUEST_PATHS: list[tuple[str, str]] = [
    ("diag-head-version", "/api/diagnostics/head/version"),
    ("diag-fault", "/api/diagnostics/fault"),
    ("diag-heater", "/api/diagnostics/heater"),
    ("diag-defroster", "/api/diagnostics/defroster"),
    ("status", "/api/status"),
    ("presets-latest", "/api/presets/latest"),
]

HTTP_TIMEOUT_S = 60.0
GAP_S = 1.5
TAIL_QUIET_S = 0.35
TAIL_MAX_S = 8.0


def strip_ansi(text: str) -> str:
    return ANSI_RE.sub("", text)


def visible_payload(raw: str) -> str:
    s = raw.strip()
    s = s.replace("<CR>", "\\r").replace("\r", "\\r")
    return s


def is_poll_line(payload: str) -> bool:
    return bool(POLL_PAYLOAD_RE.search(payload))


@dataclass
class SerialLine:
    host_ts: float
    text: str
    esp_ms: int | None = None
    direction: str | None = None
    frame_len: int | None = None
    payload: str | None = None
    poll: bool = False

    @classmethod
    def parse(cls, host_ts: float, line: str) -> SerialLine:
        m = CCAM_RE.search(line)
        if not m:
            return cls(host_ts=host_ts, text=line)
        esp_ms = int(m.group(1))
        direction = m.group(2)
        frame_len = int(m.group(3))
        payload = visible_payload(m.group(4))
        return cls(
            host_ts=host_ts,
            text=line,
            esp_ms=esp_ms,
            direction=direction,
            frame_len=frame_len,
            payload=payload,
            poll=is_poll_line(m.group(4)),
        )


class ComReader:
    def __init__(self, port: str, baud: int) -> None:
        self.port = port
        self.baud = baud
        self._lock = threading.Lock()
        self._lines: list[SerialLine] = []
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self._use_pyserial = False
        self._serial = None

    def start(self) -> None:
        try:
            import serial  # type: ignore

            self._serial = serial.Serial()
            self._serial.port = self.port
            self._serial.baudrate = self.baud
            self._serial.timeout = 0.2
            self._serial.dtr = False
            self._serial.rts = False
            self._serial.open()
            self._use_pyserial = True
        except ImportError:
            self._start_powershell_reader()
        self._thread = threading.Thread(target=self._run, name="com-reader", daemon=True)
        self._thread.start()

    def _start_powershell_reader(self) -> None:
        raise RuntimeError("pyserial required for bus capture on this host")

    def _append(self, text: str) -> None:
        line = strip_ansi(text.rstrip("\r\n"))
        if not line:
            return
        item = SerialLine.parse(time.time(), line)
        with self._lock:
            self._lines.append(item)

    def _run(self) -> None:
        assert self._serial is not None
        buf = bytearray()
        while not self._stop.is_set():
            try:
                chunk = self._serial.read(256)
            except OSError:
                break
            if not chunk:
                continue
            buf.extend(chunk)
            while True:
                pos = buf.find(b"\n")
                if pos < 0:
                    break
                raw = bytes(buf[: pos + 1])
                del buf[: pos + 1]
                try:
                    text = raw.decode("utf-8", "replace")
                except UnicodeDecodeError:
                    text = raw.decode("latin-1", "replace")
                self._append(text)

    def snapshot(self) -> list[SerialLine]:
        with self._lock:
            return list(self._lines)

    def count(self) -> int:
        with self._lock:
            return len(self._lines)

    def stop(self) -> None:
        self._stop.set()
        if self._thread is not None:
            self._thread.join(timeout=2.0)
        if self._serial is not None:
            try:
                self._serial.close()
            except OSError:
                pass


@dataclass
class HttpCapture:
    label: str
    path: str
    attempt: int
    t_start: float
    t_end: float
    reply: Reply
    line_start: int
    line_end: int
    lines: list[SerialLine] = field(default_factory=list)


def body_text(reply: Reply, limit: int = 4000) -> str:
    if reply.error:
        return reply.error
    text = reply.body.decode("utf-8", "replace")
    if len(text) > limit:
        return text[:limit] + f"... [{len(text)} bytes total]"
    return text


def wait_tail(reader: ComReader, t_after: float) -> None:
    deadline = t_after + TAIL_MAX_S
    last_ccam = t_after
    while time.time() < deadline:
        snap = reader.snapshot()
        for ln in snap:
            if ln.host_ts >= t_after and ln.direction is not None:
                last_ccam = max(last_ccam, ln.host_ts)
        if time.time() - last_ccam >= TAIL_QUIET_S:
            break
        time.sleep(0.05)


def run_get(
    client: Client,
    headers: dict[str, str],
    reader: ComReader,
    label: str,
    path: str,
    attempt: int,
) -> HttpCapture:
    line_start = reader.count()
    t_start = time.time()
    reply = client.request("GET", path, headers=headers)
    t_http = time.time()
    wait_tail(reader, t_http)
    t_end = time.time()
    line_end = reader.count()
    lines = reader.snapshot()[line_start:line_end]
    return HttpCapture(
        label=label,
        path=path,
        attempt=attempt,
        t_start=t_start,
        t_end=t_end,
        reply=reply,
        line_start=line_start,
        line_end=line_end,
        lines=lines,
    )


def format_line(ln: SerialLine) -> str:
    tags: list[str] = []
    if ln.poll and ln.direction == "TX":
        tags.append("poll")
    tag = f" [{' '.join(tags)}]" if tags else ""
    return f"  {time.strftime('%H:%M:%S', time.localtime(ln.host_ts))}.{int((ln.host_ts % 1) * 1000):03d}{tag} {ln.text}"


def tx_rx_summary(lines: list[SerialLine]) -> tuple[list[str], list[str], list[str]]:
    tx_rows: list[str] = []
    rx_rows: list[str] = []
    delays: list[str] = []
    last_tx: SerialLine | None = None
    for ln in lines:
        if ln.direction == "TX" and ln.payload is not None:
            tx_rows.append(f"TX esp={ln.esp_ms} len={ln.frame_len} {ln.payload}")
            last_tx = ln
        elif ln.direction == "RX" and ln.payload is not None:
            rx_rows.append(f"RX esp={ln.esp_ms} len={ln.frame_len} {ln.payload}")
            if last_tx is not None and ln.esp_ms is not None and last_tx.esp_ms is not None:
                delays.append(f"TX({last_tx.esp_ms})->RX({ln.esp_ms}) delta={ln.esp_ms - last_tx.esp_ms}ms esp")
                last_tx = None
    return tx_rows, rx_rows, delays


def format_capture(c: HttpCapture) -> list[str]:
    out: list[str] = []
    out.append(f"=== {c.label} attempt {c.attempt} GET {c.path} ===")
    out.append(
        f"window {time.strftime('%H:%M:%S', time.localtime(c.t_start))}.."
        f"{time.strftime('%H:%M:%S', time.localtime(c.t_end))} "
        f"({(c.t_end - c.t_start) * 1000:.0f}ms host)"
    )
    out.append(f"HTTP {c.reply.status}")
    out.append(f"body: {body_text(c.reply)}")
    tx_rows, rx_rows, delays = tx_rx_summary(c.lines)
    out.append("summary:")
    if tx_rows:
        out.extend(f"  {r}" for r in tx_rows)
    else:
        out.append("  (no TX ccam lines)")
    if rx_rows:
        out.extend(f"  {r}" for r in rx_rows)
    else:
        out.append("  (no RX ccam lines)")
    if delays:
        out.extend(f"  {d}" for d in delays)
    out.append("console:")
    if c.lines:
        out.extend(format_line(ln) for ln in c.lines)
    else:
        out.append("  (empty)")
    out.append("")
    return out


def compact_report(captures: list[HttpCapture]) -> list[str]:
    out = ["--- compact ---"]
    for c in captures:
        tx_rows, rx_rows, delays = tx_rx_summary(c.lines)
        tx_s = "; ".join(tx_rows) if tx_rows else "-"
        rx_s = "; ".join(rx_rows) if rx_rows else "-"
        d_s = "; ".join(delays) if delays else "-"
        out.append(
            f"{c.path} #{c.attempt}: HTTP {c.reply.status} | TX: {tx_s} | RX: {rx_s} | delay: {d_s}"
        )
    return out


def transport_note() -> str:
    tp = ROOT / "libs" / "ccam" / "src" / "transport.cpp"
    if tp.is_file():
        return f"transport.cpp present at {tp} (not parsed in this run)"
    return (
        "transport.cpp not in workspace; from tools/test_device_lock.cpp: on RX timeout "
        "partial bytes are kept in buffer (Status::Timeout, n>0) — whether ccam logs partial "
        "RX depends on firmware logging around transact (source not checked in-tree)."
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="Capture COM ccam bus log during read-only GETs")
    parser.add_argument("--host", default="192.168.6.220")
    parser.add_argument("--port", type=int, default=80)
    parser.add_argument("--com", default="COM19")
    parser.add_argument("--baud", type=int, default=115200)
    args = parser.parse_args()

    password = os.environ.get("ESP_CAM_PASSWORD", "")
    if not password or not allow_login():
        print("Need ESP_CAM_PASSWORD and ESP_CAM_ALLOW_LOGIN=1", file=sys.stderr)
        return 2

    reader = ComReader(args.com, args.baud)
    try:
        reader.start()
    except Exception as exc:
        print(f"COM open failed: {exc}", file=sys.stderr)
        return 3

    time.sleep(0.5)
    client = Client(args.host, args.port, HTTP_TIMEOUT_S)
    if not open_operator(client, password):
        reader.stop()
        print("login failed", file=sys.stderr)
        return 1

    headers = client.headers("cookie-ui") or {}
    if not headers:
        reader.stop()
        print("no session headers", file=sys.stderr)
        return 1

    captures: list[HttpCapture] = []
    try:
        for label, path in REQUEST_PATHS:
            for attempt in (1, 2):
                cap = run_get(client, headers, reader, label, path, attempt)
                captures.append(cap)
                time.sleep(GAP_S)
    finally:
        client.request("POST", "/api/auth/logout", headers=client.headers("cookie-ui"))
        reader.stop()

    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    header = [
        f"host={args.host}:{args.port} com={args.com} baud={args.baud}",
        f"capture_end={time.strftime('%Y-%m-%d %H:%M:%S')}",
        transport_note(),
        "",
    ]
    body_lines: list[str] = []
    for cap in captures:
        body_lines.extend(format_capture(cap))
    body_lines.extend(compact_report(captures))
    OUT_PATH.write_text("\n".join(header + body_lines) + "\n", encoding="utf-8")
    print(OUT_PATH.read_text(encoding="utf-8"))
    return 0


if __name__ == "__main__":
    sys.exit(main())