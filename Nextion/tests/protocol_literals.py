"""Guard RC5 dispatch and component keys. Fixtures use independent wire values."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1] / "nex"
checks = {
    "components.hpp": re.compile(r'\b(?:key|set)\s*\(\s*"|\badd\(\s*"[a-z]'),
    "application.hpp": re.compile(
        r'\b(?:h|header|expect)\s*(?:[=!<>]=?|=)\s*(?:0x[0-9a-f]+|[1-9]\d{1,2})\b', re.I),
}
assert checks["components.hpp"].search('this->key("val")')
assert checks["application.hpp"].search('f.header == 0x65')
assert checks["application.hpp"].search('active.expect = 113')
assert not checks["application.hpp"].search('h == msg::evTouch::Header')
assert not checks["components.hpp"].search('key(attr::key::Val)')
for name, pattern in checks.items():
    for line, source in enumerate((root / name).read_text(encoding="utf8").splitlines(), 1):
        if pattern.search(source.partition("//")[0]):
            raise SystemExit(f"{name}:{line}: {source.strip()}")
print("PASS Nextion protocol literals")
