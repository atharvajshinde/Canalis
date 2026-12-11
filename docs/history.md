# Session history: the CLI's transcripts, as Canalis reads them

Verified on 11 Dec 2026 against `claude` **2.1.345**, on all 173 transcripts on the dev machine (139 top-level files,
596 MB) and the fixtures in `tests/fixtures/history/`. The format is internal to the CLI and undocumented, so all of
it lives in one reader (`src/backends/claudecode/Transcript.cpp`), read-only, and tolerant: unknown record types are
ignored, malformed lines are counted and skipped.

Tools: `build/canalis-history list` (what the sidebar shows), `show FILE` (a conversation as history items),
`check` (reads everything, prints timing and any session whose shown branch leaves records out).

## Where

- `~/.claude/projects/<folder>/<session-id>.jsonl`, or `$CLAUDE_CONFIG_DIR/projects/...`.
- `<folder>` is the working folder with every character that is not an ASCII letter or digit replaced by `-`
  (`/home/u/A.R.C` → `-home-u-A-R-C`). Lossy, so the real folder comes from the records' `cwd`.
- Subagents: `<session-id>/subagents/agent-<id>.jsonl` plus `agent-<id>.meta.json`, whose `toolUseId` names the
  Agent call in the main transcript.

## Resume and fork (tested live)

- `--resume <id>` appends to the **same** file and keeps the same session ID (stream-json and `-p` alike).
- `--session-id <uuid>` works for a new session: the file is `<uuid>.jsonl`. Canalis uses it so a new chat has its
  ID before the CLI starts.
- `--resume <id> --fork-session --session-id <uuid>` writes a new file `<uuid>.jsonl` holding a copy of the history
  (same message uuids), then the new turn. The source file is unchanged.

## Records

One JSON object per line. The ones Canalis uses:

| `type` | Used for |
|---|---|
| `user` | prompts (string content, or `text` blocks), tool results (`tool_result` blocks) |
| `assistant` | `text`, `thinking` (often stored empty), `tool_use` blocks; `message.model` |
| `system`, subtype `compact_boundary` | "Conversation compacted" marker; `logicalParentUuid` links across it |
| `ai-title` (`aiTitle`) | generated title |
| `custom-title` (`customTitle`) | title set with `/rename`; beats `ai-title` |
| `agent-name` (`agentName`) | title fallback |
| `attachment` | nothing shown, but it is a link in the uuid chain |

Seen and ignored (counts across the dev machine): `data-flow-records`, `api-request*`, `last-prompt`,
`atis-latch`, `session-owner`, `mode`, `permission-mode`, `queue-operation`, `file-history-*`, `tools-used`,
`agent-color`, `cost-state`, `derived-from`, `frame-link`, `pr-link`, `continued-in`, `artifact-*`.
The large ones (`api-request*`, `data-flow-records`, ...) start with `{"type":"…"`, so the reader skips them by
prefix without parsing. Summaries also skip `attachment` lines that way; full loads cannot (chain links).

User records that are not something the user typed:
- `isMeta: true` (caveats, skill bodies, messages from other sessions), `isCompactSummary: true`: hidden.
- `<command-name>/x</command-name>…<command-args>a</command-args>` → shown as `/x a`.
- `<bash-input>cmd</bash-input>` → `! cmd`.
- `<local-command-stdout>`, `<bash-stdout>`, `<task-notification>`, `<system-reminder>`, `Caveat:` → hidden.
- Leading `<ide_opened_file>…</ide_opened_file>` / `<system-reminder>` blocks are stripped from a prompt.
- `[Request interrupted by user]` / `[… for tool use]` → a "Stopped" marker.

## The branch shown

Records link with `uuid` / `parentUuid`. Rewinding (editing an earlier prompt) leaves the old path in the file.
The reader:
1. Takes the last `user`/`assistant` record as the leaf and walks `parentUuid` back (through `attachment` records;
   at a compact boundary, through `logicalParentUuid`).
2. **Parallel tool calls branch too**: with two calls in one message, the CLI chains only one path; the other
   `tool_use` and/or `tool_result` hangs off a side branch (seen in `g_bash`). Side branches that hold only
   tool calls, tool results and thinking are pulled back in. A side branch with a prompt or text in it is a
   rewound path and stays out.
3. Sorts the kept records by file order (time order), and drops duplicate results for the same call.

On the dev machine, 8 of 139 sessions show fewer records than the file holds; all 8 are real rewinds or a
session that continued elsewhere (`continued-in`).

## Cost (measured)

- Summaries of all 139 files (596 MB): 3.8–3.9 s, once. Afterwards the SQLite cache (keyed by path, size, mtime)
  makes a re-scan a `stat` per file (11 fixture files: 0 ms).
- Full load of all 139: 4.8 s, about 35 ms per file on average. Opening the largest (6 MB, ~400 records) in the app
  took about 1 s including app start.
