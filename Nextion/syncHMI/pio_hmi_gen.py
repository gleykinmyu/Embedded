# PlatformIO script: generate nexHmiConfig.hpp from a Nextion .HMI file.
#
# Hooked from Nextion/library.json:
#   "build": { "extraScript": "syncHMI/pio_hmi_gen.py" }
#
# Project platformio.ini:
#   custom_hmi_profile = legacy | v1
#   custom_hmi_gen  = off | onchange | always | check
#   custom_hmi_contract = src/MyPanel.json  (optional)
#   custom_hmi_strict = yes (optional)
#   custom_hmi_file = src/MyPanel.HMI
#   custom_hmi_out  = src/UI/nexHmiConfig.hpp   (optional)
#   custom_font_gen = off | onchange | always   (also: 0 | 1 | 2)
#
# custom_font_gen uses custom_hmi_file and appends fonts to custom_hmi_out.
# Both flags default to off — no-op unless the project opts in.
# Import("env") is provided by PlatformIO.

Import("env")

import subprocess
import sys
from pathlib import Path

_env = env  # PlatformIO injects `env`


def _normalize_mode(raw, option):
    key = raw.strip().lower()
    aliases = {
        "0": "off",
        "off": "off",
        "none": "off",
        "no": "off",
        "false": "off",
        "1": "onchange",
        "onchange": "onchange",
        "change": "onchange",
        "ifchanged": "onchange",
        "2": "always",
        "always": "always",
        "check": "check",
        "force": "always",
        "yes": "always",
        "true": "always",
    }
    if key not in aliases:
        sys.stderr.write(
            "pio_hmi_gen: unknown %s=%r; "
            "use off | onchange | always | check (or 0 | 1 | 2)\n" % (option, raw)
        )
        _env.Exit(1)
    return aliases[key]


def _option_entries(raw):
    """Project options may be a string, a list, or a comma-separated list."""
    if raw is None:
        return []
    if isinstance(raw, (list, tuple)):
        items = raw
    else:
        items = str(raw).replace(",", "\n").splitlines()
    entries = []
    for item in items:
        text = str(item).strip().strip("'\"")
        if text:
            entries.append(text)
    return entries


def _find_sync_script(project_dir, script_name):
    """Locate a syncHMI script (SCons may not define __file__)."""
    candidates = []

    try:
        candidates.append(Path(__file__).resolve().parent / script_name)
    except NameError:
        pass

    # Prefer the project and explicitly configured libraries over any ancestor.
    project = Path(project_dir).resolve()
    candidates.append(project / "lib" / "Nextion" / "syncHMI" / script_name)

    for entry in _option_entries(_env.GetProjectOption("lib_extra_dirs", default="")):
        base = Path(entry)
        if not base.is_absolute():
            base = project / base
        candidates.append(base / "Nextion" / "syncHMI" / script_name)

    here = project
    for _ in range(4):
        if here.name == "Nextion":
            candidates.append(here / "syncHMI" / script_name)
        candidates.append(here / "libs" / "Nextion" / "syncHMI" / script_name)
        parent = here.parent
        if parent == here:
            break
        here = parent

    seen = set()
    for c in candidates:
        try:
            resolved = c.resolve()
        except OSError:
            continue
        if resolved in seen:
            continue
        seen.add(resolved)
        if resolved.is_file():
            return resolved

    tried = "\n".join("  %s" % p for p in seen) or "  (none)"
    sys.stderr.write(
        "pio_hmi_gen: %s not found. Tried:\n%s\n" % (script_name, tried)
    )
    return None


def _project_path(project_dir, rel):
    path = Path(rel)
    if not path.is_absolute():
        path = project_dir / path
    return path.resolve()


def _require_hmi(project_dir, option):
    hmi_rel = _env.GetProjectOption("custom_hmi_file", default="").strip()
    if not hmi_rel:
        sys.stderr.write(
            "pio_hmi_gen: %s is enabled but custom_hmi_file is empty\n" % (option,)
        )
        _env.Exit(1)
    hmi_path = _project_path(project_dir, hmi_rel)
    if not hmi_path.is_file():
        sys.stderr.write("pio_hmi_gen: HMI not found: %s\n" % hmi_path)
        _env.Exit(1)
    return hmi_path


def main():
    if _env.IsCleanTarget():
        return
    project = Path(_env["PROJECT_DIR"]).resolve()
    def option(name, default=""):
        return _env.GetProjectOption(name, default=default).strip()

    widgets = _normalize_mode(option("custom_hmi_gen", "off"), "custom_hmi_gen")
    fonts = _normalize_mode(option("custom_font_gen", "off"), "custom_font_gen")
    if widgets == fonts == "off":
        return
    profile = option("custom_hmi_profile", "v1" if widgets != "off" else "legacy")
    if widgets == "off" and profile != "legacy":
        sys.stderr.write("v1 fonts require custom_hmi_gen\n")
        _env.Exit(1)
    hmi = _require_hmi(project, "custom_hmi_file")
    out = _project_path(project, _env.subst(option("custom_hmi_out", "src/UI/nexHmiConfig.hpp")))
    name = "hmi2font.py" if widgets == "off" else "hmi2config.py"
    script = _find_sync_script(project, name)
    if script is None:
        _env.Exit(1)
    # Compare the rendered content even if the HMI timestamp did not change.
    # Combining both steps prevents publishing a half-updated header.
    cmd = [sys.executable, "-B", str(script), "-i", str(hmi), "-o", str(out)]
    if widgets != "off":
        cmd.extend(["--update", "--profile", profile])
        if fonts != "off":
            cmd.append("--fonts")
        if option("custom_hmi_contract"):
            cmd.extend(["--contract", str(_project_path(project, option("custom_hmi_contract")))])
        if option("custom_hmi_strict").lower() in ("1", "true", "yes", "on"):
            cmd.append("--strict")
    if "check" in (widgets, fonts):
        cmd.append("--check")
    print("pio_hmi_gen: %s" % " ".join(cmd))
    result = subprocess.run(cmd, cwd=str(project))
    if result.returncode:
        _env.Exit(result.returncode)


main()
