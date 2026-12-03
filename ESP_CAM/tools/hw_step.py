#!/usr/bin/env python3
"""Single-action bench CLI for ESP_CAM HTTP + optional COM bus trace."""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
import time
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from hw_bus_capture import ComReader, visible_payload
from test_http_api import Client, TIMEOUT_S, UI, allow_login, open_operator

HW_DIR = ROOT / "build" / "hw"
SESSION_FILE = HW_DIR / ".session"
DEFAULT_COM = "COM19"
AXES = ("pan", "tilt", "zoom", "focus")


def load_cookie() -> str:
    if SESSION_FILE.is_file():
        return SESSION_FILE.read_text(encoding="utf-8").strip()
    return os.environ.get("ESP_CAM_COOKIE", "").strip()


def save_cookie(cookie: str) -> None:
    HW_DIR.mkdir(parents=True, exist_ok=True)
    SESSION_FILE.write_text(cookie.strip(), encoding="utf-8")


def auth_headers(client: Client, *, relogin: bool = False) -> dict[str, str] | None:
    client.cookie = load_cookie()
    headers = client.headers("cookie-ui")
    if headers and not relogin:
        probe = client.request("GET", "/api/auth/session", headers=headers)
        if probe.status == 200:
            return headers
        if probe.status != 401:
            return headers
    password = os.environ.get("ESP_CAM_PASSWORD", "")
    if not password or not allow_login():
        return None
    if not open_operator(client, password):
        return None
    save_cookie(client.cookie)
    return client.headers("cookie-ui")


def request_json(
    client: Client,
    method: str,
    path: str,
    *,
    body: bytes | None = None,
    retry_auth: bool = True,
) -> tuple[dict[str, str] | None, Any]:
    headers = auth_headers(client)
    if not headers:
        return None, {"error": "no session (set ESP_CAM_PASSWORD + ESP_CAM_ALLOW_LOGIN=1)"}
    if body is not None:
        headers = dict(headers)
        headers["Content-Type"] = "application/json"
    reply = client.request(method, path, headers=headers, body=body)
    if reply.status == 401 and retry_auth:
        headers = auth_headers(client, relogin=True)
        if not headers:
            return None, {"error": "re-login failed"}
        if body is not None:
            headers["Content-Type"] = "application/json"
        reply = client.request(method, path, headers=headers, body=body)
    try:
        parsed = json.loads(reply.body.decode("utf-8")) if reply.body else None
    except json.JSONDecodeError:
        parsed = {"raw": reply.body.decode("utf-8", "replace")}
    return headers, {
        "status": reply.status,
        "content_type": reply.content_type,
        "body": parsed,
        "raw": reply.body.decode("utf-8", "replace"),
    }


def print_reply(tag: str, payload: dict[str, Any]) -> None:
    print(f"--- {tag} HTTP {payload.get('status', '?')} ---")
    body = payload.get("body")
    if body is not None:
        print(json.dumps(body, ensure_ascii=False, indent=2))
    else:
        print(payload.get("raw", ""))


def bus_dump(reader: ComReader | None, t0: float, start_index: int = 0, limit: int = 32) -> None:
    if reader is None:
        return
    for line in reader.snapshot()[start_index:][:limit]:
        rel_ms = int((line.host_ts - t0) * 1000)
        if line.direction and line.payload is not None:
            poll = " [poll]" if line.poll else ""
            print(f"BUS {rel_ms:+5d}ms {line.direction} {line.payload}{poll}")
        elif line.text and line.direction:
            print(f"BUS {rel_ms:+5d}ms LOG {line.text[:120]}")


def compact_status(data: dict[str, Any]) -> str:
    head = data.get("head") if isinstance(data.get("head"), dict) else {}
    camera = data.get("camera") if isinstance(data.get("camera"), dict) else {}
    motion = data.get("motion") if isinstance(data.get("motion"), dict) else {}
    axes = motion.get("axes") if isinstance(motion.get("axes"), dict) else {}
    limits = data.get("limits") if isinstance(data.get("limits"), dict) else {}
    presets = data.get("presets") if isinstance(data.get("presets"), dict) else {}
    parts = [
        f"head.power={head.get('power')}",
        f"powered={head.get('powered')}",
        f"optics_alive={head.get('optics_alive')}",
        f"camera.tx={camera.get('transmitter')} alive={camera.get('alive')}",
        f"motion rate={motion.get('rate')} axes={axes} stop_failed={motion.get('stop_failed')}",
        f"presets latest={presets.get('latest')} active={presets.get('active')}",
        f"limits={limits}",
    ]
    return " | ".join(str(p) for p in parts)


def cmd_status(client: Client, *, bus: bool) -> int:
    reader = None
    t0 = time.time()
    bus_from = 0
    if bus:
        reader = ComReader(DEFAULT_COM, 115200)
        reader.start()
        bus_from = reader.count()
    _h, payload = request_json(client, "GET", "/api/status")
    print_reply("status", payload)
    body = payload.get("body") if isinstance(payload, dict) else None
    if isinstance(body, dict) and body.get("ok") and isinstance(body.get("data"), dict):
        print(compact_status(body["data"]))
    bus_dump(reader, t0, bus_from)
    if reader:
        reader.stop()
    return 0 if payload.get("status") == 200 else 1


def cmd_get(client: Client, path: str, query: str | None) -> int:
    full = path if not query else f"{path}?{query}"
    if not full.startswith("/"):
        full = "/" + full
    _h, payload = request_json(client, "GET", full)
    print_reply("get", payload)
    return 0 if payload.get("status") == 200 else 1


def cmd_call(client: Client, method: str, path: str, json_text: str | None) -> int:
    if not path.startswith("/"):
        path = "/" + path
    body = json_text.encode("utf-8") if json_text else None
    _h, payload = request_json(client, method.upper(), path, body=body)
    print_reply(f"{method.upper()}", payload)
    return 0 if 200 <= int(payload.get("status", 0)) < 300 else 1


def motion_stop(client: Client) -> None:
    request_json(client, "POST", "/api/motion/stop", retry_auth=False)


def cmd_pulse(client: Client, axis: str, speed: int, *, bus: bool) -> int:
    if axis not in AXES:
        print(f"unknown axis {axis}", file=sys.stderr)
        return 2
    reader = None
    t0 = time.time()
    if bus:
        reader = ComReader(DEFAULT_COM, 115200)
        reader.start()
    try:
        body = json.dumps({axis: speed}).encode()
        bus_from = reader.count() if reader else 0
        _h, motion = request_json(client, "POST", "/api/motion", body=body)
        print_reply("pulse motion", motion)
        bus_dump(reader, t0, bus_from)
        stop_pending_ms: int | None = None
        idle_ms: int | None = None
        deadline = time.time() + 3.0
        while time.time() < deadline:
            _h, st = request_json(client, "GET", "/api/status", retry_auth=False)
            data = st.get("body", {}).get("data") if isinstance(st.get("body"), dict) else {}
            axes = data.get("motion", {}).get("axes", {}) if isinstance(data, dict) else {}
            state = axes.get(axis) if isinstance(axes, dict) else None
            elapsed = int((time.time() - t0) * 1000)
            if stop_pending_ms is None and state == "stop_pending":
                stop_pending_ms = elapsed
            if state == "idle":
                idle_ms = elapsed
                break
            time.sleep(0.05)
        print(f"pulse {axis}@{speed}: stop_pending={stop_pending_ms}ms idle={idle_ms}ms")
        if idle_ms is None:
            print("WARNING: axis still not idle after 3s — sending stop", file=sys.stderr)
            bus_from = reader.count() if reader else 0
            request_json(client, "POST", "/api/motion/stop", retry_auth=False)
            bus_dump(reader, t0, bus_from)
            return 1
        return 0
    finally:
        if reader:
            reader.stop()


def parse_hold_axes(spec: list[str]) -> list[tuple[str, int, float]]:
    """hold pan=20,tilt=-20 3"""
    if len(spec) < 2:
        raise ValueError("hold needs axis specs and seconds")
    seconds = float(spec[-1])
    if seconds > 5:
        raise ValueError("seconds must be <= 5")
    text = ",".join(spec[:-1])
    rows: list[tuple[str, int, float]] = []
    for chunk in text.split(","):
        if "=" not in chunk:
            raise ValueError(f"bad axis spec {chunk}")
        axis, speed_s = chunk.split("=", 1)
        axis = axis.strip()
        speed = int(speed_s.strip())
        if axis not in AXES:
            raise ValueError(f"unknown axis {axis}")
        if abs(speed) > 40:
            raise ValueError(f"speed {speed} out of range (max 40)")
        rows.append((axis, speed, seconds))
    if not rows:
        raise ValueError("no axes")
    sec = rows[0][2]
    return [(a, s, sec) for a, s, _ in rows]


def cmd_hold(client: Client, spec: list[str]) -> int:
    rows = parse_hold_axes(spec)
    seconds = rows[0][2]
    try:
        t_end = time.time() + seconds
        max_gap = 0.0
        bad: list[str] = []
        while time.time() < t_end:
            body_obj = {axis: speed for axis, speed, _ in rows}
            t_req = time.time()
            _h, reply = request_json(client, "POST", "/api/motion", body=json.dumps(body_obj).encode())
            t_done = time.time()
            gap = t_done - t_req
            max_gap = max(max_gap, gap)
            if reply.get("status") != 200 or not (isinstance(reply.get("body"), dict) and reply["body"].get("ok")):
                bad.append(f"HTTP {reply.get('status')} {reply.get('body')}")
            sleep_left = 0.25 - (time.time() - t_req)
            if sleep_left > 0:
                time.sleep(sleep_left)
        motion_stop(client)
        _h, st = request_json(client, "GET", "/api/status", retry_auth=False)
        axes = {}
        if isinstance(st.get("body"), dict):
            data = st.get("body", {}).get("data", {})
            if isinstance(data, dict):
                axes = data.get("motion", {}).get("axes", {})
        print(f"hold max successful response gap={max_gap*1000:.0f}ms (want <800ms)")
        if bad:
            print("hold non-ok responses:")
            for line in bad:
                print(f"  {line}")
        print(f"axes after stop: {axes}")
        return 0 if max_gap < 0.8 and not bad else 1
    except (ValueError, KeyboardInterrupt) as exc:
        print(f"hold aborted: {exc}", file=sys.stderr)
        motion_stop(client)
        return 2


class FakeClient:
    def __init__(self) -> None:
        self.t = 0.0
        self.axis_state = "moving"
        self.calls: list[tuple[str, str, bytes | None]] = []

    def request(self, method: str, path: str, *, headers=None, body=None):
        from test_http_api import Reply

        self.calls.append((method, path, body))
        if method == "POST" and path == "/api/motion/stop":
            self.axis_state = "idle"
            return Reply(200, "application/json", b'{"ok":true,"data":{"axes":["pan"],"delivery":"transmitted"}}', {"ok": True})
        if method == "POST" and path == "/api/motion":
            self.axis_state = "stop_pending"
            return Reply(200, "application/json", b'{"ok":true,"data":{"axes":{"pan":20},"lease_ms":800,"delivery":"transmitted"}}', {"ok": True})
        if method == "GET" and path == "/api/status":
            self.t += 0.05
            if self.t >= 0.15:
                self.axis_state = "idle"
            payload = {"ok": True, "data": {"motion": {"axes": {"pan": self.axis_state}}}}
            raw = json.dumps(payload).encode()
            return Reply(200, "application/json", raw, payload)
        return Reply(404, "application/json", b"{}", {})


def selftest_pulse_logic() -> bool:
    fake = FakeClient()
    body = json.dumps({"pan": 20}).encode()
    fake.request("POST", "/api/motion", body=body)
    t0 = time.time()
    idle_ms = None
    while time.time() - t0 < 3.0:
        st = fake.request("GET", "/api/status")
        data = st.json_body.get("data", {}) if isinstance(st.json_body, dict) else {}
        state = data.get("motion", {}).get("axes", {}).get("pan")
        if state == "idle":
            idle_ms = int((time.time() - t0) * 1000)
            break
        time.sleep(0.05)
    return idle_ms is not None


def selftest() -> int:
    if not selftest_pulse_logic():
        print("selftest pulse failed", file=sys.stderr)
        return 1
    rows = parse_hold_axes(["pan=10", "0.2"])
    if not rows or rows[0][1] != 10:
        print("selftest hold parse failed", file=sys.stderr)
        return 1
    try:
        parse_hold_axes(["pan=99", "1"])
        print("selftest hold speed limit failed", file=sys.stderr)
        return 1
    except ValueError:
        pass
    print("PASS hw_step selftest")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="ESP_CAM bench step tool")
    parser.add_argument("--host", default=os.environ.get("ESP_CAM_HOST", ""))
    parser.add_argument("--port", type=int, default=80)
    parser.add_argument("--bus", action="store_true", help="Mirror COM19 bus during the action")
    parser.add_argument("--selftest", action="store_true", help="Offline pulse/hold checks")
    sub = parser.add_subparsers(dest="cmd", required=False)

    sub.add_parser("status", help="Compact GET /api/status")
    g = sub.add_parser("get", help="GET path [query]")
    g.add_argument("path")
    g.add_argument("query", nargs="?", default=None)
    c = sub.add_parser("call", help="HTTP call with optional JSON body")
    c.add_argument("method")
    c.add_argument("path")
    c.add_argument("json_body", nargs="?", default=None)
    p = sub.add_parser("pulse", help="One POST /api/motion then poll until idle")
    p.add_argument("axis")
    p.add_argument("speed", type=int)
    h = sub.add_parser("hold", help="Repeat motion for seconds (max 5), multi-axis: pan=20,tilt=-20 3")
    h.add_argument("spec", nargs="+")
    sub.add_parser("stop", help="POST /api/motion/stop")

    args = parser.parse_args()
    if args.selftest:
        return selftest()
    if not args.cmd:
        parser.error("subcommand required unless --selftest")
    if not args.host:
        print("--host required (or ESP_CAM_HOST)", file=sys.stderr)
        return 2
    client = Client(args.host, args.port, TIMEOUT_S)

    if args.cmd == "status":
        return cmd_status(client, bus=args.bus)
    if args.cmd == "get":
        return cmd_get(client, args.path, args.query)
    if args.cmd == "call":
        return cmd_call(client, args.method, args.path, args.json_body)
    if args.cmd == "pulse":
        return cmd_pulse(client, args.axis, args.speed, bus=args.bus)
    if args.cmd == "hold":
        try:
            return cmd_hold(client, args.spec)
        except KeyboardInterrupt:
            motion_stop(client)
            return 2
    if args.cmd == "stop":
        _h, payload = request_json(client, "POST", "/api/motion/stop")
        print_reply("stop", payload)
        return 0 if payload.get("status") == 200 else 1
    return 2


if __name__ == "__main__":
    sys.exit(main())