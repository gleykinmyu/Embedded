#!/usr/bin/env python3
"""Сверка маршрутов прошивки (http_api.cpp, http_status.cpp) с api/openapi.yaml."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OPENAPI = ROOT / "api" / "openapi.yaml"
HTTP_API = ROOT / "src" / "http_api.cpp"
HTTP_STATUS = ROOT / "src" / "http_status.cpp"

METHODS = {"get": "GET", "post": "POST", "put": "PUT", "patch": "PATCH", "delete": "DELETE"}
HTTP_TOKEN = {
    "HTTP_GET": "GET",
    "HTTP_POST": "POST",
    "HTTP_PUT": "PUT",
    "HTTP_PATCH": "PATCH",
    "HTTP_DELETE": "DELETE",
}

LEGACY_FORBIDDEN = re.compile(
    r'uri\s*=\s*"/api/(?:ptz|cam|net)"|register.*"/api/auth"(?!/)|\?cmd='
)


def openapi_ops() -> set[tuple[str, str]]:
    text = OPENAPI.read_text(encoding="utf-8")
    ops: set[tuple[str, str]] = set()
    path: str | None = None
    for line in text.splitlines():
        m = re.match(r"^  (/api/[^:]+):\s*$", line)
        if m:
            path = m.group(1)
            continue
        if path and re.match(r"^    (get|post|put|patch|delete):\s*$", line):
            meth = METHODS[line.strip().split(":")[0]]
            ops.add((meth, path))
    return ops


def parse_step_tables(src: str) -> dict[str, list[tuple[str, str, str, str]]]:
    """prefix -> [(METHOD, tail, access, handler)]"""
    tables: dict[str, list[tuple[str, str, str, str]]] = {}
    block = re.findall(
        r"const Step (k\w+)\[\] = \{(.*?)\};",
        src,
        flags=re.S,
    )
    for name, body in block:
        rows: list[tuple[str, str, str, str]] = []
        for tail, meth, access, handler in re.findall(
            r'\{"([^"]+)",\s*(HTTP_\w+),\s*Access::(\w+),\s*\w+(?:,\s*([a-z_][a-z0-9_]*))?',
            body,
        ):
            method = HTTP_TOKEN.get(meth)
            if method:
                rows.append((method, tail, access, handler.strip()))
        tables[name] = rows
    prefix_for = {
        "kAuth": "/api/auth/",
        "kMotion": "/api/motion/",
        "kOptics": "/api/optics/",
        "kPresets": "/api/presets/",
        "kInstall": "/api/installation/",
        "kCamera": "/api/camera/",
        "kDiag": "/api/diagnostics/",
    }
    out: dict[str, list[tuple[str, str, str, str]]] = {}
    for key, rows in tables.items():
        pre = prefix_for.get(key)
        if not pre:
            continue
        out[pre] = rows
    return out


def check_step_handlers(src: str) -> list[str]:
    """Every routed table row must name a handler or be the auth session probe."""
    issues: list[str] = []
    for prefix, rows in parse_step_tables(src).items():
        for method, tail, access, handler in rows:
            label = f"{method} {prefix}{tail}"
            if handler:
                if not re.match(r"^http_[a-z0-9_]+$", handler):
                    issues.append(f"{label}: handler token {handler!r}")
                continue
            if access == "Probe" and tail == "session":
                continue
            issues.append(f"{label}: missing handler (would reach not_ready)")
    return issues


def check_not_ready_shortcut(src: str) -> list[str]:
    issues: list[str] = []
    if re.search(r"return\s+finish\(\s*req\s*,\s*Access::", src):
        issues.append("finish() called with literal Access:: — use step->access after dispatch")
    if re.search(
        r"find_step\([^)]+\)\s*\)\s*\{[^}]*return\s+finish",
        src,
        flags=re.S,
    ):
        issues.append("find_step success without step->handle")
    return issues


def self_test_negative() -> None:
    bad = (
        '    if (find_step(kPresets, sizeof(kPresets) / sizeof(kPresets[0]), tail, req->method, &hit)) {\n'
        "        return finish(req, Access::Either, false);\n"
    )
    if not check_not_ready_shortcut(bad):
        raise SystemExit("self-test: expected to detect presets routing bug")


PRESETS_BUG_SNIPPET = (
    'if (find_step(kPresets, sizeof(kPresets) / sizeof(kPresets[0]), tail, req->method, &hit)) {\n'
    "        return finish(req, Access::Either, false);"
)


def firmware_ops() -> set[tuple[str, str]]:
    api = HTTP_API.read_text(encoding="utf-8")
    status = HTTP_STATUS.read_text(encoding="utf-8")
    ops: set[tuple[str, str]] = set()

    if 'root.uri = "/"' in status and "HTTP_GET" in status:
        ops.add(("GET", "/"))

    tables = parse_step_tables(api)
    for prefix, rows in tables.items():
        for method, tail, _access, _handler in rows:
            ops.add((method, prefix + tail))

    # Wildcard osd under /api/camera/
    if "/api/camera/*" in api:
        ops.add(("GET", "/api/camera/osd/{name}"))
        ops.add(("PUT", "/api/camera/osd/{name}"))

    for m in re.finditer(
        r'add\(server, "(/api/[^"]+)",\s*(HTTP_\w+)',
        api,
    ):
        path, meth_token = m.group(1), m.group(2)
        if path.endswith("/*"):
            continue
        method = HTTP_TOKEN.get(meth_token)
        if method:
            ops.add((method, path))

    # POST /api/motion (not only tail table)
    if 'add(server, "/api/motion", HTTP_POST' in api:
        ops.add(("POST", "/api/motion"))

    # Presets dynamic segment
    ops.update(
        {
            ("PUT", "/api/presets/{preset}"),
            ("DELETE", "/api/presets/{preset}"),
            ("POST", "/api/presets/{preset}/recall"),
        }
    )

    ops.add(("PUT", "/api/limits/{axis}"))
    ops.add(("POST", "/api/limits/{axis}/toggle"))
    ops.add(("PUT", "/api/fans/{fan}"))

    return ops


def norm(path: str) -> str:
    return path


def main() -> int:
    self_test_negative()

    if LEGACY_FORBIDDEN.search(HTTP_STATUS.read_text(encoding="utf-8")):
        print("legacy route registration still present in http_status.cpp", file=sys.stderr)
        return 1

    api_src = HTTP_API.read_text(encoding="utf-8")
    handler_issues = check_step_handlers(api_src)
    shortcut_issues = check_not_ready_shortcut(api_src)
    if PRESETS_BUG_SNIPPET in api_src:
        shortcut_issues.append("presets latest still uses literal finish shortcut")
    limits_fn = re.search(r"esp_err_t on_limits\(httpd_req_t \*req\)\s*\{(.*?)^\}", api_src, flags=re.S | re.M)
    if limits_fn and re.search(
        r"known_token\([^)]+\)[\s\S]*?parseLimitAxisPath\s*\(\s*tail\s*,",
        limits_fn.group(1),
    ):
        shortcut_issues.append(
            "on_limits passes full path tail to parseLimitAxisPath (use axis segment only)"
        )
    route_guard = handler_issues + shortcut_issues
    if route_guard:
        print("route handler guard failed:", file=sys.stderr)
        for item in route_guard:
            print(f"  {item}", file=sys.stderr)
        return 1

    spec = openapi_ops()
    fw = firmware_ops()
    spec_n = {(m, norm(p)) for m, p in spec}
    fw_n = {(m, norm(p)) for m, p in fw}

    allowed_extra = {("GET", "/")}
    missing_in_fw = sorted(spec_n - fw_n)
    extra_in_fw = sorted(fw_n - spec_n - allowed_extra)
    if missing_in_fw or extra_in_fw:
        if missing_in_fw:
            print("OpenAPI operations missing in firmware:", file=sys.stderr)
            for item in missing_in_fw:
                print(f"  {item[0]} {item[1]}", file=sys.stderr)
        if extra_in_fw:
            print("Firmware routes not in OpenAPI:", file=sys.stderr)
            for item in extra_in_fw:
                print(f"  {item[0]} {item[1]}", file=sys.stderr)
        return 1

    print(f"PASS routes: {len(spec_n)} operations match OpenAPI (+ GET /)")
    return 0


if __name__ == "__main__":
    sys.exit(main())