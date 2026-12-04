#!/usr/bin/env python3
"""Validate host/hw JSON samples against OpenAPI response schemas."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

import yaml
from jsonschema import Draft202012Validator
from jsonschema.exceptions import ValidationError

ROOT = Path(__file__).resolve().parents[1]
OPENAPI = ROOT / "api" / "openapi.yaml"

METHODS = {"get", "post", "put", "patch", "delete"}


def load_spec() -> dict[str, Any]:
    return yaml.safe_load(OPENAPI.read_text(encoding="utf-8"))


def resolve_ref(spec: dict[str, Any], ref: str) -> Any:
    if not ref.startswith("#/"):
        return ref
    node: Any = spec
    for part in ref[2:].split("/"):
        node = node[part]
    return node


def schema_validator(spec: dict[str, Any], schema: dict[str, Any]) -> Draft202012Validator:
    return Draft202012Validator({**schema, "components": spec.get("components", {})})


def test_repeated_refs() -> None:
    ref = {"$ref": "#/components/schemas/TestNumber"}
    spec = {"components": {"schemas": {"TestNumber": {"type": "integer"}}}}
    schema = {"type": "object", "properties": {"first": ref, "second": ref}}
    validator = schema_validator(spec, schema)
    if not validator.is_valid({"first": 1, "second": 2}):
        raise AssertionError("identical refs must both accept valid values")
    if validator.is_valid({"first": 1, "second": "invalid"}):
        raise AssertionError("the second ref accepted an invalid value")


def operation_index(spec: dict[str, Any]) -> dict[str, dict[str, Any]]:
    out: dict[str, dict[str, Any]] = {}
    for path, item in spec.get("paths", {}).items():
        if not isinstance(item, dict):
            continue
        for meth, op in item.items():
            if meth not in METHODS or not isinstance(op, dict):
                continue
            op_id = op.get("operationId")
            if op_id:
                out[str(op_id)] = {"method": meth.upper(), "path": path, "operation": op}
    return out


def response_schema(spec: dict[str, Any], operation: dict[str, Any], status: int = 200) -> dict[str, Any] | None:
    responses = operation.get("responses") or {}
    entry = responses.get(str(status))
    if not isinstance(entry, dict):
        return None
    if "$ref" in entry:
        entry = resolve_ref(spec, entry["$ref"])
    content = entry.get("content") or {}
    json_ct = content.get("application/json")
    if isinstance(json_ct, dict):
        schema = json_ct.get("schema")
        return schema if isinstance(schema, dict) else None
    return None


def validate_file(path: Path, spec: dict[str, Any], schema: dict[str, Any]) -> str | None:
    try:
        body = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return str(exc)
    try:
        schema_validator(spec, schema).validate(body)
    except ValidationError as exc:
        return exc.message
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description="Validate JSON samples vs OpenAPI")
    parser.add_argument(
        "dirs",
        nargs="*",
        type=Path,
        default=[ROOT / "build" / "host" / "samples"],
        help="Sample directories (also pass build/hw/samples for live)",
    )
    args = parser.parse_args()

    test_repeated_refs()
    spec = load_spec()
    ops = operation_index(spec)

    files: list[Path] = []
    for d in args.dirs:
        if not d.is_dir():
            print(f"skip missing directory: {d}", file=sys.stderr)
            continue
        files.extend(sorted(d.glob("*.json")))

    if not files:
        print("no sample files found", file=sys.stderr)
        return 1

    fails = 0
    for path in files:
        stem = path.stem
        if "__" not in stem:
            print(f"FAIL {path.name}: expected <operationId>__<variant>.json", file=sys.stderr)
            fails += 1
            continue
        op_id, variant = stem.split("__", 1)
        status_tag, separator, _ = variant.partition("_")
        status = int(status_tag) if separator and status_tag.isdecimal() else 200
        meta = ops.get(op_id)
        if not meta:
            print(f"FAIL {path.name}: unknown operationId {op_id}", file=sys.stderr)
            fails += 1
            continue
        schema = response_schema(spec, meta["operation"], status)
        if schema is None:
            print(f"FAIL {path.name}: no JSON schema for {status}", file=sys.stderr)
            fails += 1
            continue
        err = validate_file(path, spec, schema)
        if err:
            print(f"FAIL {path.name}: {err}", file=sys.stderr)
            fails += 1
        else:
            print(f"PASS {path.name}")

    if fails:
        print(f"{fails} sample(s) failed", file=sys.stderr)
        return 1
    print(f"PASS samples: {len(files)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())