"""Проверяет, что DeviceLock не удерживается на время HTTP, malloc, паузы и printf.

Без устройства и без прошивки. Запуск: python tools/test_lock_scope.py

Замок — объявление переменной `DeviceLock имя(...)` (с префиксом Ph350Ctrl:: или без).
Он держится до конца блока, где объявлен. Определения конструктора и деструктора,
комментарии и строки `class` замком не считаются. Самопроверка в конце убеждается, что
сканер видит замок в каждой форме объявления.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FILES = [
    ROOT / "src" / "http_status.cpp",
    ROOT / "src" / "cli_eth01.cpp",
    ROOT / "src" / "ph350_ctrl.cpp",
    # REST-слой: ответ, разбор тела и сборка JSON — только после отпускания замка.
    ROOT / "src" / "http_motion.cpp",
    ROOT / "src" / "http_head.cpp",
    ROOT / "src" / "http_setup.cpp",
    ROOT / "src" / "http_device.cpp",
    ROOT / "src" / "http_motion_core.cpp",
    ROOT / "src" / "http_head_core.cpp",
    ROOT / "src" / "http_observe.cpp",
    ROOT / "src" / "http_camera.cpp",
    ROOT / "src" / "http_camera_core.cpp",
    ROOT / "src" / "http_diag.cpp",
    ROOT / "src" / "http_diag_core.cpp",
]

FORBIDDEN = (
    r"send_json",
    r"httpd_resp_\w+",
    r"http_send_\w+",
    r"http_finish_ok",
    r"http_read_object",
    r"http_require_body",
    r"cJSON_(?:Create|Print|Parse|Add)\w*",
    r"malloc",
    r"printf",
    r"putchar",
    r"vTaskDelay",
)
FORBIDDEN_RE = [(token, re.compile(rf"\b(?:{token})\b")) for token in FORBIDDEN]

LOCK_DECL = re.compile(r"\bDeviceLock\s+\w+\s*[({]")


def strip_comments(text: str) -> str:
    """Убирает блочные и строчные комментарии, сохраняя номера строк."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group().count("\n"), text, flags=re.S)
    return "\n".join(line.split("//", 1)[0] for line in text.split("\n"))


def violations_in_text(name: str, text: str) -> list[str]:
    depth = 0
    locks: list[int] = []
    found: list[str] = []
    for lineno, line in enumerate(strip_comments(text).split("\n"), 1):
        for ch in line:
            if ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                while locks and locks[-1] > depth:
                    locks.pop()
        if LOCK_DECL.search(line) and "class " not in line:
            locks.append(depth)
        if not locks:
            continue
        for token, pattern in FORBIDDEN_RE:
            if pattern.search(line):
                found.append(f"{name}:{lineno}: {token} under DeviceLock")
    return found


def violations(path: Path) -> list[str]:
    return violations_in_text(path.name, path.read_text(encoding="utf-8"))


def self_check() -> list[str]:
    """Сканер обязан видеть замок во всех формах и отпускать его в конце блока."""
    problems: list[str] = []
    cases = {
        "qualified": "void f() {\n    Ph350Ctrl::DeviceLock dev(pt_);\n    httpd_resp_send(r);\n}\n",
        "unqualified": "void f() {\n    DeviceLock guard(*this);\n    vTaskDelay(1);\n}\n",
        "inner block": "void f() {\n    {\n        Ph350Ctrl::DeviceLock dev(*c);\n        http_send_ok(r, d);\n    }\n}\n",
    }
    for label, text in cases.items():
        if not violations_in_text(label, text):
            problems.append(f"self-check: {label} lock not detected")
    clean = (
        "void f() {\n    {\n        Ph350Ctrl::DeviceLock dev(*c);\n        c->x();\n    }\n"
        "    http_send_ok(r, d);\n}\n"
        "/*\n * DeviceLock в комментарии, http_send_ok(r)\n */\n"
        "Ph350Ctrl::DeviceLock::DeviceLock(Ph350Ctrl& c) : ctrl_(c) {}\n"
        "void g() { printf(\"x\"); }\n"
    )
    leaked = violations_in_text("clean", clean)
    if leaked:
        problems.append(f"self-check: false positive {leaked}")
    return problems


def main() -> int:
    bad: list[str] = self_check()
    for path in FILES:
        bad.extend(violations(path))
    if bad:
        print("FAIL")
        for item in bad:
            print(item)
        return 1
    print(f"PASS lock scope ({len(FILES)} files)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
