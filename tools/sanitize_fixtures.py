#!/usr/bin/env python3
"""Copy raw recordings into tests/fixtures/ with personal data removed.

Usage: tools/sanitize_fixtures.py <recording-dir> <fixtures-dir>

Reads every *.ndjson in <recording-dir> (written by `canalis-spike --record`), and writes a
sanitized copy with the same name. Each line stays one JSON message. Replaced:
  - the account object (email, organization) and login/org UUIDs
  - the home folder path and user name
  - anything that looks like an email address
  - local socket paths
Fails if a known personal string survives.
"""
import getpass
import json
import os
import re
import sys
from pathlib import Path

HOME = os.path.expanduser("~")
USER = getpass.getuser()
EMAIL_RE = re.compile(r"[\w.+-]+@[\w-]+\.[\w.]+")
PLACEHOLDER_HOME = "/home/user"


def clean_string(s: str) -> str:
    s = s.replace(HOME, PLACEHOLDER_HOME)
    s = EMAIL_RE.sub("user@example.com", s)
    s = re.sub(rf"\b{re.escape(USER)}\b", "user", s)
    return s


def clean(value, key=None):
    if key == "account" and isinstance(value, dict):
        return {k: ("redacted" if isinstance(v, str) else v) for k, v in value.items()}
    if key in ("stored_login_organization_uuid", "messaging_socket_path") and isinstance(value, str):
        return "redacted"
    if isinstance(value, dict):
        return {k: clean(v, k) for k, v in value.items()}
    if isinstance(value, list):
        return [clean(v) for v in value]
    if isinstance(value, str):
        return clean_string(value)
    return value


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    src, dst = Path(sys.argv[1]), Path(sys.argv[2])
    dst.mkdir(parents=True, exist_ok=True)
    files = sorted(src.glob("*.ndjson"))
    if not files:
        print(f"no .ndjson files in {src}", file=sys.stderr)
        return 1
    for f in files:
        out_lines = []
        for line in f.read_text(encoding="utf-8").splitlines():
            if not line.strip():
                continue
            out_lines.append(json.dumps(clean(json.loads(line)), ensure_ascii=False, separators=(",", ":")))
        text = "\n".join(out_lines) + "\n"
        for needle in (HOME, f"/{USER}/"):
            if needle in text:
                print(f"{f.name}: personal string survived: {needle!r}", file=sys.stderr)
                return 1
        if EMAIL_RE.search(text):
            print(f"{f.name}: email survived", file=sys.stderr)
            return 1
        (dst / f.name).write_text(text, encoding="utf-8")
        print(f"{f.name}: {len(out_lines)} lines")
    return 0


if __name__ == "__main__":
    sys.exit(main())
