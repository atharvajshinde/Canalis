#!/usr/bin/env python3
"""Copy real `claude` session transcripts into tests/fixtures/history/ with personal data removed.

Usage: tools/sanitize_transcripts.py <projects-folder> <out-folder> <session-id>...

<projects-folder> is one folder of ~/.claude/projects (one working folder). Each session's
<id>.jsonl, and its <id>/subagents/ files, are written to
<out-folder>/<encoded sanitized cwd>/, like the CLI lays them out.

What changes, so the files are small and hold nothing personal:
  - dropped: request logs and accounting records (api-request*, data-flow-records,
    session-owner, atis-latch, cost-state, derived-from, queue-operation, tools-used)
  - attachment records keep only their uuid links and attachment type (they carry the
    system prompt, CLAUDE.md files and tool lists)
  - every string: home folder, user name and email addresses replaced, as in
    tools/sanitize_fixtures.py
Fails if a known personal string survives.
"""
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from sanitize_fixtures import EMAIL_RE, HOME, USER, clean, clean_string  # noqa: E402

DROP = {
    "api-request", "api-request-blob", "api-request-route", "api-request-shape", "data-flow-records",
    "session-owner", "atis-latch", "cost-state", "derived-from", "queue-operation", "tools-used",
}
LINK_KEYS = ("type", "uuid", "parentUuid", "logicalParentUuid", "isSidechain", "timestamp", "sessionId", "agentId")


def encode(cwd: str) -> str:
    return re.sub(r"[^A-Za-z0-9]", "-", cwd)


def sanitize_record(rec: dict):
    t = rec.get("type")
    if t in DROP:
        return None
    if t == "attachment":
        out = {k: rec[k] for k in LINK_KEYS if k in rec}
        out["attachment"] = {"type": (rec.get("attachment") or {}).get("type", "unknown")}
        return clean(out)
    return clean(rec)


def sanitize_file(src: Path, dst: Path) -> int:
    lines = []
    for line in src.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        rec = sanitize_record(json.loads(line))
        if rec is not None:
            lines.append(json.dumps(rec, ensure_ascii=False, separators=(",", ":")))
    text = "\n".join(lines) + "\n"
    for needle in (HOME, f"/{USER}/"):
        if needle in text:
            raise SystemExit(f"{src.name}: personal string survived: {needle!r}")
    if EMAIL_RE.search(text):
        raise SystemExit(f"{src.name}: email survived")
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_text(text, encoding="utf-8")
    return len(lines)


def main() -> int:
    if len(sys.argv) < 4:
        print(__doc__, file=sys.stderr)
        return 2
    src, out, ids = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3:]
    for sid in ids:
        transcript = src / f"{sid}.jsonl"
        cwd = None
        for line in transcript.read_text(encoding="utf-8").splitlines():
            if line.strip():
                cwd = json.loads(line).get("cwd")
                if cwd:
                    break
        if not cwd:
            raise SystemExit(f"{sid}: no cwd in transcript")
        project = out / encode(clean_string(cwd))
        n = sanitize_file(transcript, project / transcript.name)
        print(f"{sid}: {n} records -> {project.name}/")
        sub = src / sid / "subagents"
        if sub.is_dir():
            for f in sorted(sub.iterdir()):
                dst = project / sid / "subagents" / f.name
                if f.suffix == ".jsonl":
                    print(f"  {f.name}: {sanitize_file(f, dst)} records")
                elif f.name.endswith(".meta.json"):
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    dst.write_text(json.dumps(clean(json.loads(f.read_text())), ensure_ascii=False) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
