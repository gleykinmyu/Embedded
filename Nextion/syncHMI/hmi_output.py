"""Shared checks for configuration and font generation."""
import difflib
import os
from pathlib import Path
import re
import tempfile


def read(path):
    return path.read_bytes().decode("utf-8") if path.exists() else None


def markers(text):
    seen = set()
    active = None
    for line in text.splitlines():
        if not line.strip().startswith("// GENERATED-HMI-"):
            continue
        match = re.fullmatch(r"// GENERATED-HMI-(BEGIN|END):([a-zA-Z0-9_-]+)", line)
        if not match:
            raise ValueError(f"invalid marker: {line!r}")
        op, name = match.groups()
        if op == "BEGIN":
            if active or name in seen:
                raise ValueError(f"duplicate or nested marker {name}")
            active = name
            seen.add(name)
        elif name != active:
            raise ValueError(f"unmatched marker {name}")
        else:
            active = None
    if active:
        raise ValueError(f"missing end marker {active}")
    return seen


def publish(path, original, text, check):
    # Preserve all user-owned bytes, including the original line endings.
    if original == text:
        print(f"Unchanged {path}")
        return 0
    if original is not None:
        delta = difflib.unified_diff(original.splitlines(), text.splitlines(), n=1, lineterm="")
        for index, line in enumerate(delta):
            if index >= 24:
                print("... (remaining changes omitted)")
                break
            print(line)
    if check:
        print(f"Stale or missing {path}")
        return 2
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, prefix=".hmi-", delete=False) as f:
            tmp = Path(f.name)
            f.write(text.encode("utf-8"))
        if read(path) != original:
            raise ValueError(f"concurrent change to {path}, retry")
        if original is not None:
            tmp.chmod(path.stat().st_mode)
        os.replace(tmp, path)
    finally:
        if tmp is not None and tmp.exists():
            tmp.unlink()
    print(f"Updated {path}")
    return 0
