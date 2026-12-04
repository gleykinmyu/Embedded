"""Build and run HttpAuth with host doubles for the ESP-IDF dependencies."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile

project = Path(__file__).resolve().parents[1]
compiler = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
if not compiler:
    raise SystemExit("test_http_auth requires a GNU-compatible C++ compiler")
with tempfile.TemporaryDirectory() as work:
    exe = Path(work) / ("test_http_auth.exe" if os.name == "nt" else "test_http_auth")
    subprocess.run(
        [
            compiler, "-std=gnu++17", "-Wall", "-Wextra", "-O1", "-pthread",
            "-I", str(project / "tools/auth_host"),
            "-I", str(project / "include"),
            "-I", str(project.parent / "libs/ccam/include"),
            str(project / "src/http_auth.cpp"), str(project / "tools/test_http_auth.cpp"),
            "-o", str(exe),
        ],
        check=True,
    )
    subprocess.run([exe], check=True, timeout=30)
