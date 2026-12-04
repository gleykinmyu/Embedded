"""Check the assembled ESP_CAM page offline, or read a specified deployed page."""

import argparse
import re
import subprocess
import urllib.request

from build_www import assemble


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--url", help="Optional URL of the deployed UI")
    args = parser.parse_args()
    if args.url:
        with urllib.request.urlopen(args.url, timeout=8) as response:
            html = response.read().decode("utf-8")
    else:
        html = assemble()
    if 'max="100"' not in html or 'value="60"' not in html or 'max="49"' in html:
        raise SystemExit("unexpected default speed control markup")
    scripts = re.findall(r"<script>(.*?)</script>", html, flags=re.DOTALL)
    if len(scripts) != 1:
        raise SystemExit("expected one assembled script")
    subprocess.run(["node", "--check", "-"], input=scripts[0], encoding="utf-8", check=True)
    print("PASS assembled UI and inline JavaScript")


if __name__ == "__main__":
    main()
