"""Запрещает чтение заголовков/caller после первой отправки ответа в http_* обработчиках.

esp_http_server стирает заголовки запроса после httpd_resp_send / httpd_resp_send_chunk.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GLOB = "http_*.cpp"

HANDLER = re.compile(r"^esp_err_t\s+(http_\w+)\s*\(")
SEND = re.compile(r"\b(?:httpd_resp_send(?:_chunk)?|send_chunk)\s*\(")
FORBIDDEN = (
    ("http_caller", re.compile(r"\bhttp_caller\s*\(")),
    ("http_operator", re.compile(r"\bhttp_operator\s*\(")),
    ("http_presented", re.compile(r"\bhttp_presented\s*\(")),
    ("http_slide_operator", re.compile(r"\bhttp_slide_operator\s*\(")),
    ("http_ui_client", re.compile(r"\bhttp_ui_client\s*\(")),
    ("http_finish_ok", re.compile(r"\bhttp_finish_ok\s*\(")),
    ("httpd_req_get_hdr", re.compile(r"\bhttpd_req_get_hdr_value")),
    ("httpd_req_get_cookie", re.compile(r"\bhttpd_req_get_cookie_val\b")),
)


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group().count("\n"), text, flags=re.S)
    return "\n".join(line.split("//", 1)[0] for line in text.split("\n"))


def split_handlers(text: str) -> list[tuple[str, list[str]]]:
    lines = strip_comments(text).split("\n")
    handlers: list[tuple[str, list[str]]] = []
    i = 0
    while i < len(lines):
        m = HANDLER.match(lines[i].lstrip())
        if not m:
            i += 1
            continue
        name = m.group(1)
        depth = 0
        started = False
        body: list[str] = []
        while i < len(lines):
            line = lines[i]
            for ch in line:
                if ch == "{":
                    depth += 1
                    started = True
                elif ch == "}":
                    depth -= 1
            body.append(line)
            i += 1
            if started and depth <= 0:
                break
        handlers.append((name, body))
    return handlers


def scan_handler(name: str, body: list[str]) -> list[str]:
    sent = False
    found: list[str] = []
    for lineno, line in enumerate(body, 1):
        if SEND.search(line):
            sent = True
        if not sent:
            continue
        for label, pattern in FORBIDDEN:
            if pattern.search(line):
                found.append(f"{name}:{lineno}: {label} after response send")
    return found


def scan_file(path: Path) -> list[str]:
    text = path.read_text(encoding="utf-8")
    bad: list[str] = []
    for name, body in split_handlers(text):
        bad.extend(scan_handler(f"{path.name}:{name}", body))
    return bad


def self_check() -> list[str]:
    problems: list[str] = []
    bad_case = """
esp_err_t http_camera_get_values(httpd_req_t *req) {
    send_chunk(req, "x", 1);
    if (http_caller(req) == Caller::None) {
        return ESP_FAIL;
    }
    return ESP_OK;
}
"""
    hits = scan_handler("self_bad", split_handlers(bad_case)[0][1])
    if not hits:
        problems.append("self-check: must detect http_caller after send_chunk")
    good_case = """
esp_err_t http_camera_get_osd_catalog(httpd_req_t *req) {
    http_slide_operator(req);
    send_chunk(req, head, 1);
    for (size_t i = 0; i < n; ++i) {
        send_chunk(req, item, n);
    }
    return send_chunk(req, tail, 1);
}
"""
    clean = scan_handler("self_good", split_handlers(good_case)[0][1])
    if clean:
        problems.append(f"self-check: false positive {clean}")
    pin_case = """
esp_err_t http_camera_get_values(httpd_req_t *req) {
    send_chunk(req, "x", 1);
    if (!http_caller_pinned(req, &pin)) {
        return ESP_FAIL;
    }
    return ESP_OK;
}
"""
    pin_hits = scan_handler("self_pin", split_handlers(pin_case)[0][1])
    if pin_hits:
        problems.append(f"self-check: pinned check flagged {pin_hits}")
    return problems


def main() -> int:
    bad = self_check()
    src = ROOT / "src"
    for path in sorted(src.glob(GLOB)):
        bad.extend(scan_file(path))
    if bad:
        print("FAIL")
        for item in bad:
            print(item)
        return 1
    nfiles = len(list(src.glob(GLOB)))
    print(f"PASS stream headers ({nfiles} files)")
    return 0


if __name__ == "__main__":
    sys.exit(main())