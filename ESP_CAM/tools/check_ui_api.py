#!/usr/bin/env python3
"""Check that the web UI only calls operations that exist in api/openapi.yaml.

Scans src/www (js, html; not vendor, not the generated status.html):
  * every pair  'METHOD', '/api/...'  (api(...) calls, hold.js, operation tables)
    must be a method+path of openapi.yaml (path params compared as {});
  * every other '/api/...' string literal must be a path of the spec;
  * no legacy /api/ptz, /api/cam, /api/net, /api/auth?;
  * every fetch( must take a literal '/api/...' or buildUrl(...) (the one helper in app.js);
  * template literals with ${} in an /api path are rejected (not checkable).

Only stdlib + PyYAML (installed with openapi-spec-validator).
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

try:
    import yaml
except ImportError:
    print("PyYAML is required (python -m pip install -r tools/requirements-api.txt)", file=sys.stderr)
    sys.exit(2)

ROOT = Path(__file__).resolve().parents[1]
WWW = ROOT / "src" / "www"
SPEC = ROOT / "api" / "openapi.yaml"
METHODS = {"get", "post", "put", "patch", "delete"}

PAIR = re.compile(r"""(['"])(GET|POST|PUT|PATCH|DELETE)\1\s*,\s*(['"`])(/api/[^'"`]*)\3""")
LITERAL = re.compile(r"""(['"`])(/api/[^'"`\s]*)\1""")
LEGACY = re.compile(r"/api/(?:ptz|cam|net)(?![A-Za-z0-9_-])|/api/auth\?")
FETCH = re.compile(r"\bfetch\(\s*([^,)]*)")


def norm(path: str) -> str:
    path = path.split("?", 1)[0]
    return re.sub(r"\{[^}]*\}", "{}", path)


def load_spec() -> tuple[set[tuple[str, str]], set[str]]:
    spec = yaml.safe_load(SPEC.read_text(encoding="utf-8"))
    ops: set[tuple[str, str]] = set()
    paths: set[str] = set()
    for path, item in spec["paths"].items():
        paths.add(norm(path))
        for key in item:
            if key in METHODS:
                ops.add((key.upper(), norm(path)))
    return ops, paths


def www_files() -> list[Path]:
    out: list[Path] = []
    for p in sorted(WWW.rglob("*")):
        if not p.is_file() or p.suffix not in (".js", ".html"):
            continue
        rel = p.relative_to(WWW).parts
        if rel[0] == "vendor" or p.name == "status.html":
            continue
        out.append(p)
    return out


def line_of(text: str, pos: int) -> int:
    return text.count("\n", 0, pos) + 1


def main() -> int:
    ops, paths = load_spec()
    errors: list[str] = []
    used: set[tuple[str, str]] = set()
    pair_count = 0

    for f in www_files():
        text = f.read_text(encoding="utf-8")
        rel = f.relative_to(ROOT).as_posix()

        for m in LEGACY.finditer(text):
            errors.append(f"{rel}:{line_of(text, m.start())}: legacy API path {m.group(0)!r}")

        pair_spans: list[tuple[int, int]] = []
        for m in PAIR.finditer(text):
            pair_count += 1
            method, quote, path = m.group(2), m.group(3), m.group(4)
            where = f"{rel}:{line_of(text, m.start())}"
            pair_spans.append((m.start(4), m.end(4)))
            if quote == "`" and "${" in path:
                errors.append(f"{where}: dynamic template path {path!r} (use '{{param}}' + opt.path)")
                continue
            key = (method, norm(path))
            if key not in ops:
                errors.append(f"{where}: {method} {path} is not in openapi.yaml")
            else:
                used.add(key)

        for m in LITERAL.finditer(text):
            if any(a <= m.start(2) < b for a, b in pair_spans):
                continue
            where = f"{rel}:{line_of(text, m.start())}"
            if "${" in m.group(2):
                errors.append(f"{where}: dynamic path literal {m.group(2)!r}")
            elif norm(m.group(2)) not in paths:
                errors.append(f"{where}: path {m.group(2)!r} is not in openapi.yaml")

        for m in FETCH.finditer(text):
            arg = m.group(1).strip()
            if arg.startswith(("'/api/", '"/api/')):
                continue
            if arg.startswith("buildUrl("):
                continue
            errors.append(f"{rel}:{line_of(text, m.start())}: fetch({arg}) must use a literal /api path or buildUrl()")

    unused = sorted(ops - used)
    print(f"checked {pair_count} method+path pairs in {len(www_files())} files; "
          f"{len(used)}/{len(ops)} spec operations used by the UI")
    if unused:
        print("spec operations without UI call (informational): " +
              ", ".join(f"{m} {p}" for m, p in unused))
    if errors:
        for e in errors:
            print("FAIL " + e, file=sys.stderr)
        print(f"{len(errors)} problem(s)", file=sys.stderr)
        return 1
    print("ui api check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
