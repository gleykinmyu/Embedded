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


def dynamic_ops(api: str) -> set[tuple[str, str]]:
    """Count dynamic routes only when registered and dispatched by the expected branch."""
    api = re.sub(
        r'("(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)*\')|/\*.*?\*/|//[^\n]*',
        lambda m: m.group(1) or " ",
        api,
        flags=re.S,
    )
    wildcard = dict(re.findall(r'add\(server, "(/api/[^"]+/)\*",\s*any,\s*(\w+),', api))
    out: set[tuple[str, str]] = set()
    cases = (
        ("/api/presets/", "parsePresetPathSegment(tail,&rest,&preset)",
         "if(rest[0]=='\\0'){", "{preset}", "PUT", "http_put_preset_store(req,preset)"),
        ("/api/presets/", "parsePresetPathSegment(tail,&rest,&preset)",
         "if(rest[0]=='\\0'){", "{preset}", "DELETE", "http_delete_preset(req,preset)"),
        ("/api/presets/", "parsePresetPathSegment(tail,&rest,&preset)",
         'if(strcmp(rest,"/recall")==0){', "{preset}/recall", "POST", "http_post_preset_recall(req,preset)"),
        ("/api/limits/", "parseLimitAxisPath(axis_name,&axis)",
         "if(rest[0]=='\\0'){", "{axis}", "PUT", "http_put_limit(req,axis)"),
        ("/api/limits/", "parseLimitAxisPath(axis_name,&axis)",
         'if(strcmp(rest,"/toggle")==0){', "{axis}/toggle", "POST", "http_post_limit_toggle(req,axis)"),
        ("/api/camera/", 'if(strncmp(tail,"osd/",4)==0&&strcmp(tail,"osd/catalog")!=0&&osd_name(tail+4)){',
         "", "osd/{name}", "GET", "http_camera_get_osd(req)"),
        ("/api/camera/", 'if(strncmp(tail,"osd/",4)==0&&strcmp(tail,"osd/catalog")!=0&&osd_name(tail+4)){',
         "", "osd/{name}", "PUT", "http_camera_put_osd(req)"),
    )
    bodies = {}
    for prefix, handler in wildcard.items():
        match = re.search(rf"esp_err_t\s+{handler}\(httpd_req_t \*req\)\s*\{{(.*?)^\}}", api, re.S | re.M)
        if match:
            body = re.sub(r"\s+", "", match.group(1))
            if f'path_tail(req?req->uri:nullptr,"{prefix}",tail,sizeof(tail))' in body:
                bodies[prefix] = body
    for prefix, segment, branch, path, method, handler in cases:
        body = bodies.get(prefix, "")
        _, found, tail = body.partition(segment)
        if not found:
            continue
        if branch:
            _, found, tail = tail.partition(branch)
            if not found:
                continue
        route = f"if(req->method==HTTP_{method}){{return{handler};}}"
        # All positive method branches precede the enclosing branch's method error.
        if route in tail.partition("returnhttp_send_method_not_allowed(req);")[0]:
            out.add((method, prefix + path))
    fan = bodies.get("/api/fans/", "")
    if ('strcmp(tail,"primary")!=0&&strcmp(tail,"secondary")!=0' in fan
            and 'if(req->method!=HTTP_PUT){returnhttp_send_method_not_allowed(req);}' in fan
            and 'returnhttp_put_fan(req,strcmp(tail,"secondary")==0);' in fan):
        out.add(("PUT", "/api/fans/{fan}"))
    return out


def test_missing_dynamic_handlers(api: str) -> None:
    expected = dynamic_ops(api)
    for old, new, operation in (
        ("return http_post_preset_recall(req, preset);", "return ESP_FAIL;", ("POST", "/api/presets/{preset}/recall")),
        ('strcmp(rest, "/toggle")', 'strcmp(rest, "/disabled")', ("POST", "/api/limits/{axis}/toggle")),
        ('"/api/camera/*"', '"/api/camera-disabled/*"', ("GET", "/api/camera/osd/{name}")),
        ("return http_put_fan(", "// return http_put_fan(", ("PUT", "/api/fans/{fan}")),
    ):
        if operation in expected and operation in dynamic_ops(api.replace(old, new, 1)):
            raise SystemExit(f"self-test: missed disabled dynamic route {operation}")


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

    ops.update(dynamic_ops(api))
    return ops


def norm(path: str) -> str:
    return path


def main() -> int:
    self_test_negative()

    if LEGACY_FORBIDDEN.search(HTTP_STATUS.read_text(encoding="utf-8")):
        print("legacy route registration still present in http_status.cpp", file=sys.stderr)
        return 1

    api_src = HTTP_API.read_text(encoding="utf-8")
    test_missing_dynamic_handlers(api_src)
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
