#!/usr/bin/env python3
"""Live GET probe: all OpenAPI GET operations, schema check, two passes for timing."""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import yaml

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from jsonschema import Draft202012Validator
from jsonschema.exceptions import ValidationError

from test_http_api import Client, Reply, TIMEOUT_S, UI, allow_login, open_operator

SPEC_PATH = ROOT / "api" / "openapi.yaml"
OUT_DIR = ROOT / "build" / "hw"
SAMPLES_DIR = OUT_DIR / "samples"
METHODS = {"get"}


def load_spec() -> dict[str, Any]:
    return yaml.safe_load(SPEC_PATH.read_text(encoding="utf-8"))


def ref_resolver(spec: dict[str, Any]):
    def resolve(ref: str) -> Any:
        if not ref.startswith("#/"):
            raise ValueError(ref)
        node: Any = spec
        for part in ref[2:].split("/"):
            node = node[part]
        return node

    return resolve


def response_schema(spec: dict[str, Any], operation: dict[str, Any], status: int, ctype: str) -> dict[str, Any] | None:
    responses = operation.get("responses") or {}
    entry = responses.get(str(status)) or responses.get("default")
    if not isinstance(entry, dict):
        return None
    if "$ref" in entry:
        entry = resolve_ref(spec, entry["$ref"])
    content = entry.get("content") or {}
    if "application/x-ndjson" in content and "ndjson" in ctype.lower():
        return content["application/x-ndjson"].get("schema")
    if "application/json" in content:
        return content["application/json"].get("schema")
    for key, item in content.items():
        if key.startswith("application/") and isinstance(item, dict):
            return item.get("schema")
    return None


def resolve_ref(spec: dict[str, Any], ref: str) -> Any:
    if not ref.startswith("#/"):
        return ref
    node: Any = spec
    for part in ref[2:].split("/"):
        node = node[part]
    return node


def deref_schema(spec: dict[str, Any], schema: Any, seen: set[str] | None = None) -> Any:
    if seen is None:
        seen = set()
    if not isinstance(schema, dict):
        return schema
    if "$ref" in schema:
        ref = schema["$ref"]
        if ref in seen:
            return {}
        seen.add(ref)
        return deref_schema(spec, resolve_ref(spec, ref), seen)
    out: dict[str, Any] = {}
    for key, val in schema.items():
        if key == "$ref":
            continue
        if isinstance(val, dict):
            out[key] = deref_schema(spec, val, seen)
        elif isinstance(val, list):
            out[key] = [deref_schema(spec, item, seen) if isinstance(item, dict) else item for item in val]
        else:
            out[key] = val
    return out


def enum_for_param(spec: dict[str, Any], param: dict[str, Any]) -> list[str]:
    schema = param.get("schema") or {}
    if "$ref" in schema:
        schema = resolve_ref(spec, schema["$ref"])
    if "enum" in schema:
        return [str(x) for x in schema["enum"]]
    if schema.get("type") == "integer":
        lo = schema.get("minimum", 1)
        return [str(lo)]
    if schema.get("default") is not None:
        return [str(schema["default"])]
    return []


def expand_requests(
    spec: dict[str, Any],
    path_tpl: str,
    operation: dict[str, Any],
    extras: dict[str, list[str]],
) -> list[tuple[str, str]]:
    """Return (path_with_query, operation_id)."""
    op_id = operation.get("operationId") or path_tpl
    params = operation.get("parameters") or []
    path_params: dict[str, list[str]] = {}
    query_sets: list[dict[str, str]] = [{}]

    for raw in params:
        p = resolve_ref(spec, raw["$ref"]) if "$ref" in raw else raw
        if not isinstance(p, dict):
            continue
        where = p.get("in")
        name = p.get("name")
        if where == "path" and name:
            key = name
            if key == "preset":
                path_params[key] = ["1"]
            elif key == "axis":
                path_params[key] = ["pan_left"]
            elif key == "fan":
                path_params[key] = ["primary"]
            elif key == "name":
                path_params[key] = extras.get("osd_names") or ["title"]
            else:
                path_params[key] = enum_for_param(spec, p) or ["1"]
        if where == "query" and name:
            if name == "view":
                query_sets = [{"view": "control"}, {"view": "displayed"}]
            elif name == "scope":
                query_sets = [{"scope": "full"}]
            else:
                for values in enum_for_param(spec, p):
                    query_sets = [{name: values}]

    path = path_tpl
    for key, vals in path_params.items():
        path = path.replace("{" + key + "}", vals[0])

    if path_tpl == "/api/camera/osd/{name}" and extras.get("osd_names"):
        paths = []
        for n in extras["osd_names"][:5]:
            paths.append(path_tpl.replace("{name}", n))
        out: list[tuple[str, str]] = []
        for p in paths:
            out.append((p, f"{op_id}:{p.split('/')[-1]}"))
        return out

    out = []
    for q in query_sets:
        qstr = "&".join(f"{k}={v}" for k, v in sorted(q.items()))
        full = path if not qstr else f"{path}?{qstr}"
        suffix = qstr.replace("&", ",") if qstr else ""
        out.append((full, f"{op_id}{('?' + suffix) if suffix else ''}"))
    return out


def list_get_operations(spec: dict[str, Any], extras: dict[str, list[str]]) -> list[tuple[str, str, dict[str, Any]]]:
    rows: list[tuple[str, str, dict[str, Any]]] = []
    for path_tpl, item in spec.get("paths", {}).items():
        if not isinstance(item, dict) or "get" not in item:
            continue
        op = item["get"]
        for full, label in expand_requests(spec, path_tpl, op, extras):
            rows.append((full, label, op))
    return sorted(rows, key=lambda r: r[0])


def check_envelope(body: object, status: int) -> str | None:
    if status == 200 and "ndjson" not in str(status):
        if not isinstance(body, dict):
            return "тело не объект"
        if body.get("ok") is not True:
            return "ok не true"
        if "data" not in body:
            return "нет data"
    if status >= 400:
        if not isinstance(body, dict):
            return "error не объект"
        if body.get("ok") is not False:
            return "ok не false"
        err = body.get("error")
        if not isinstance(err, dict) or not isinstance(err.get("code"), str):
            return "нет error.code"
    return None


def validate_json(spec: dict[str, Any], schema: dict[str, Any] | None, body: object) -> str | None:
    if schema is None or body is None:
        return None
    if "$ref" in schema:
        schema = resolve_ref(spec, schema["$ref"])
    try:
        resolved = deref_schema(spec, schema)
        Draft202012Validator(resolved).validate(body)
    except ValidationError as exc:
        return exc.message
    return None


@dataclass
class Row:
    label: str
    path: str
    status: int = 0
    ms: float = 0.0
    schema_ok: str = "—"
    err_code: str = ""
    note: str = ""
    pass_ms: list[float] = field(default_factory=list)


def read_ndjson(client: Client, path: str, headers: dict[str, str]) -> tuple[int, str, list[dict], float]:
    t0 = time.perf_counter()
    reply = client.request("GET", path, headers=headers)
    ms = (time.perf_counter() - t0) * 1000
    if reply.status != 200 or "ndjson" not in reply.content_type.lower():
        body = reply.json_body if isinstance(reply.json_body, dict) else {}
        return reply.status, reply.content_type, [body] if body else [], ms
    lines: list[dict] = []
    text = reply.body.decode("utf-8", "replace")
    for line in text.splitlines():
        if not line.strip():
            continue
        try:
            lines.append(json.loads(line))
        except json.JSONDecodeError:
            lines.append({"_parse_error": line[:80]})
    return reply.status, reply.content_type, lines, ms


def motion_stop_if_needed(client: Client, headers: dict[str, str]) -> str | None:
    st = client.request("GET", "/api/status", headers=headers)
    body = st.json_body if isinstance(st.json_body, dict) else {}
    data = body.get("data") if isinstance(body, dict) else {}
    motion = data.get("motion") if isinstance(data, dict) else {}
    axes = motion.get("axes") if isinstance(motion, dict) else {}
    if isinstance(axes, dict) and any(v != "idle" for v in axes.values()):
        client.request("POST", "/api/motion/stop", headers=headers)
        return "motion not idle: POST /api/motion/stop sent"
    return None


def osd_names(client: Client, headers: dict[str, str]) -> tuple[list[str], str]:
    rep = client.request("GET", "/api/camera/osd/catalog", headers=headers)
    body = rep.json_body if isinstance(rep.json_body, dict) else {}
    data = body.get("data") if isinstance(body, dict) else {}
    items = data.get("items") if isinstance(data, dict) else None
    names: list[str] = []
    note = ""
    if isinstance(items, list):
        for item in items:
            if isinstance(item, dict) and isinstance(item.get("name"), str) and item["name"]:
                names.append(item["name"])
    if not names:
        note = "osd catalog items empty — osd path probes skipped"
    return names[:8], note


def operation_id_from_label(label: str) -> str:
    return label.split(":")[0].split("?")[0]


def save_live_sample(label: str, body: bytes) -> None:
    if not body:
        return
    op_id = operation_id_from_label(label)
    SAMPLES_DIR.mkdir(parents=True, exist_ok=True)
    (SAMPLES_DIR / f"{op_id}__live.json").write_bytes(body)


def run_pass(
    client: Client,
    spec: dict[str, Any],
    headers: dict[str, str],
    ops: list[tuple[str, str, dict[str, Any]]],
    table: dict[str, Row],
    *,
    save_artifacts: bool,
) -> None:
    for path, label, operation in ops:
        row = table.setdefault(label, Row(label=label, path=path.split("?")[0]))
        if path.startswith("/api/auth/token"):
            t0 = time.perf_counter()
            reply = client.request("GET", path, headers=headers)
            ms = (time.perf_counter() - t0) * 1000
            row.pass_ms.append(ms)
            row.status = reply.status
            row.ms = ms
            row.schema_ok = "skip"
            row.note = "token redacted"
            if reply.status == 200 and isinstance(reply.json_body, dict):
                err = check_envelope(reply.json_body, 200)
                row.err_code = err or ""
            elif isinstance(reply.json_body, dict):
                err = reply.json_body.get("error", {})
                row.err_code = err.get("code", "") if isinstance(err, dict) else ""
            continue

        if path.startswith("/api/camera/values"):
            status, ctype, lines, ms = read_ndjson(client, path, headers)
            row.pass_ms.append(ms)
            row.status = status
            row.ms = ms
            if status == 200:
                schema = response_schema(spec, operation, 200, ctype)
                issues = []
                for i, line in enumerate(lines):
                    if i == len(lines) - 1 and isinstance(line, dict) and line.get("phase") == "end":
                        continue
                    v = validate_json(spec, schema, line)
                    if v:
                        issues.append(f"L{i+1}:{v}")
                row.schema_ok = "ok" if not issues else "; ".join(issues[:3])
            else:
                body = lines[0] if lines else {}
                row.schema_ok = "n/a"
                if isinstance(body, dict):
                    err = body.get("error")
                    row.err_code = err.get("code", "") if isinstance(err, dict) else ""
            continue

        t0 = time.perf_counter()
        reply = client.request("GET", path, headers=headers)
        ms = (time.perf_counter() - t0) * 1000
        row.pass_ms.append(ms)
        row.status = reply.status
        row.ms = ms

        if save_artifacts and reply.status == 200 and "json" in reply.content_type.lower():
            save_live_sample(label, reply.body)
            if path.split("?")[0] == "/api/status":
                OUT_DIR.mkdir(parents=True, exist_ok=True)
                (OUT_DIR / "status.json").write_bytes(reply.body)
            if path.split("?")[0] == "/api/camera/catalog":
                OUT_DIR.mkdir(parents=True, exist_ok=True)
                (OUT_DIR / "catalog.json").write_bytes(reply.body)

        body = reply.json_body
        env = check_envelope(body, reply.status)
        if env:
            row.schema_ok = f"env:{env}"
        elif reply.status == 200:
            schema = response_schema(spec, operation, 200, reply.content_type)
            v = validate_json(spec, schema, body)
            row.schema_ok = "ok" if v is None else v
        else:
            row.schema_ok = "n/a"
            if isinstance(body, dict):
                err = body.get("error")
                row.err_code = err.get("code", "") if isinstance(err, dict) else ""


def format_table(table: dict[str, Row]) -> str:
    lines = [
        f"{'operation':<44} {'HTTP':>4} {'ms':>8} {'schema':<24} {'code':<20} {'stability'}",
        "-" * 120,
    ]
    for label in sorted(table):
        r = table[label]
        stab = ""
        if len(r.pass_ms) >= 2:
            d = abs(r.pass_ms[1] - r.pass_ms[0])
            stab = f"Δ{d:.0f}ms" if d > 50 else "stable"
        lines.append(
            f"{label:<44} {r.status:>4} {r.ms:>7.0f} {r.schema_ok[:24]:<24} {r.err_code:<20} {stab}"
        )
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description="GET probe for live ESP_CAM")
    parser.add_argument("--host", required=True)
    parser.add_argument("--port", type=int, default=80)
    args = parser.parse_args()

    password = os.environ.get("ESP_CAM_PASSWORD", "")
    if not password or not allow_login():
        print("Need ESP_CAM_PASSWORD and ESP_CAM_ALLOW_LOGIN=1", file=sys.stderr)
        return 2

    spec = load_spec()
    client = Client(args.host, args.port, TIMEOUT_S)
    if not open_operator(client, password):
        print("login failed", file=sys.stderr)
        return 1

    headers = client.headers("cookie-ui") or {}
    if not headers:
        print("no session headers", file=sys.stderr)
        return 1

    warn = motion_stop_if_needed(client, headers)
    osd_list, osd_note = osd_names(client, headers)
    extras = {"osd_names": osd_list}
    ops = list_get_operations(spec, extras)
    table: dict[str, Row] = {}

    run_pass(client, spec, headers, ops, table, save_artifacts=True)
    time.sleep(1.0)
    run_pass(client, spec, headers, ops, table, save_artifacts=False)

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    report = format_table(table)
    summary = [
        f"operations: {len(table)}",
        f"passes: 2",
        warn or "motion: idle",
        osd_note or f"osd names: {len(osd_list)}",
        "",
        report,
    ]
    (OUT_DIR / "h1_read_probe.txt").write_text("\n".join(summary) + "\n", encoding="utf-8")
    print("\n".join(summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())