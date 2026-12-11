# PLAN: Canalis

Written 10 Dec 2026. Status (11 Dec 2026): milestones 1–4 done; milestone 5 done except live checks of --toggle and notifications and the KDE shortcut registration. Next: full Claude Code parity, then UI polish.

## Name and lore

**Canalis** is Latin for "channel". It refers to Claude Shannon's information theory: a message crossing a noisy
*channel* from sender to receiver. The app is that channel, between you and the agent. (It is widely said, though
not confirmed here, that Claude was named after Shannon.)

- The project is lore-first. In-world names, copy and visuals follow the channel/signal theme (sender, receiver,
  signal, noise, entropy).
- **Canalis is not affiliated with Anthropic.** No "Claude" in the product name, and no Anthropic logos, colours,
  fonts or copied UI. Naming the tools it works with ("works with Claude Code") is fine.
- Never ship leaked Claude Code source. OpenCode (MIT) is fine to use and read.

## Model names ("Lore names" setting, on by default)

- In-world names come from a data file, `lore/models.json`, mapping real model ID to lore name. Nothing is hardcoded.
- An unknown model shows its real name until the file gives it a lore name.
- The real ID is always visible on hover and in Settings. Logs, errors, copied debug info and the actual `--model`
  flag always use the real ID.
- Off switch: Settings → "Lore names".

## Backend choice

Claude Code is **not** open source. We drive the official CLI through its supported headless mode:

```
claude -p --input-format stream-json --output-format stream-json \
       --verbose --include-partial-messages --permission-prompt-tool stdio \
       [--resume <id>] [--permission-mode …] [--model …]
```

Every line on stdin and stdout is one JSON message. The official Agent SDKs use the same channel. Protocol
reference: the open-source Python Agent SDK (`claude-agent-sdk-python`), including control requests
(`can_use_tool`, `interrupt`, model and permission-mode switches). Verify every message shape against real output
in milestone 1. Backend order:

1. **Claude Code** (official `claude` CLI). It uses your Claude subscription. As far as we know, Anthropic does not
   let third-party tools use subscription logins (early 2026).
2. **OpenCode** (`opencode serve`, HTTP + live events, MIT licence). Other providers and local models. Claude via
   an API key only.
3. **ACP** (Agent Client Protocol): one adapter for several CLI agents.

Both main backends sit behind the same `IAgentBackend`, so Canalis is not tied to one company.

Checked on this machine (10 Dec): `claude` 2.1.341, Qt 6.12.1, CMake.

## Goals and non-goals

- Goals:
  - a Claude Desktop-style app on Linux: streaming chat, a sidebar of past conversations, projects (working folders)
  - tool cards with diffs, permission prompts, MCP management, attachments
  - tray icon, global hotkey, Wayland-first
- Non-goals:
  - Windows or macOS
  - reimplementing the agent loop
  - calling the Anthropic API directly
  - handling auth tokens (the app uses the CLI's own login)

## Architecture

```
QML UI (Sidebar, ChatView, ToolCards, PermissionDialog, Settings)
        ▲ models (QAbstractListModel), signals
Core, C++20, no UI: SessionManager, Session, MessageModel, PermissionBroker,
                    HistoryIndex, Settings, ProjectRegistry, McpConfig
        ▲ IAgentBackend
ClaudeCodeBackend (QProcess + NDJSON) | OpenCodeBackend (later) | AcpBackend (later)
```

- **`IAgentBackend`**
  - Calls: `start(cwd, resumeId?)`, `send(content)`, `interrupt()`, `respondPermission(id, allow, updatedInput?)`,
    `setModel()`, `setPermissionMode()`.
  - Emits normalized events: `TextDelta`, `ThinkingDelta`, `ToolUseStarted`, `ToolResult`, `PermissionRequested`,
    `TurnFinished{cost, usage, durationMs}`, `Error`.
- **`ClaudeCodeBackend`**
  - One `QProcess` per live session.
  - Tolerant NDJSON parser: unknown types are logged and skipped.
  - Minimum-version check at startup.
  - Process pool: max N live sessions, idle shutdown, transparent `--resume`. Memory per process is ~150–300 MB
    (estimate).
- **`HistoryIndex`**
  - Reads `~/.claude/projects/<encoded-cwd>/<uuid>.jsonl`, read-only, and caches titles in SQLite (FTS5 for search).
  - The JSONL format is internal, so it sits behind one parser with fixture tests.

## UI stack

| Concern | Choice |
|---|---|
| UI | Qt Quick / QML, Controls 2, custom style |
| Markdown | md4c → block model → QML delegates |
| Code highlighting | KSyntaxHighlighting (KF6, standalone) |
| Diffs | own unified/side-by-side delegate from Edit/Write tool inputs |
| HTML/artifact preview | QtWebEngine, optional, loaded lazily |
| Tray / notifications | QSystemTrayIcon (SNI) + org.freedesktop.Notifications |
| Global hotkey | XDG portal GlobalShortcuts, KGlobalAccel fallback |
| Theme | always the desktop colour scheme (KDE: active scheme + kdeglobals status colours, live); `src/ui/DesktopTheme` |

## Features (Desktop app → here)

- **Sidebar:** conversations grouped by project; search, rename, delete, fork (`--fork-session`).
- **Composer:**
  - Enter sends, Shift+Enter adds a newline
  - images as base64 content blocks
  - slash-command autocomplete from the `init` message
  - model and effort pickers
- **Streaming:** text and collapsible thinking, a Stop button (`interrupt`), a cost/usage footer.
- **Tool cards:** Bash output, file reads, Edit/Write diffs, web fetches, todo checklist, nested subagent calls.
- **Permissions:**
  - Allow once / Always allow / Deny with a reason
  - a mode switcher (default / acceptEdits / plan / bypass, with a warning for bypass)
- **MCP:** a page that wraps `claude mcp list/add/remove`.
- **Settings:** path to `claude`, default model, idle timeout, theme, hotkey.

## Layout

```
CMakeLists.txt
src/core/  src/backends/claudecode/  src/markdown/  src/platform/
qml/  tests/  tests/fixtures/*.ndjson  packaging/
```

## Milestones

1. **Protocol spike:**
   - headless C++ console app: spawn `claude`, send a prompt, print normalized events
   - answer one permission request, interrupt
   - record fixtures
2. **MVP chat:** QML window, one session, streaming markdown, Stop button, `FakeBackend` built on the fixtures.
3. **Tools and permissions:** tool cards, diff view, permission broker, mode switcher. Done 11 Dec 2026.
4. **History and projects:** `HistoryIndex`, sidebar, resume, process pool. Done 11 Dec 2026.
5. **Desktop polish:** attachments, slash commands, model and effort picker, tray, hotkey, notifications, single instance. Mostly done 11 Dec 2026; dark mode follows the desktop colour scheme.
6. **MCP and settings pages.**
7. **Optional:** WebEngine preview; OpenCode or ACP backend.
8. **Packaging:** AUR PKGBUILD first. Flatpak later (it needs host `claude` and arbitrary folder access).

## Token estimate (rough, not measured)

- Milestones 1–6: ~15–40M tokens processed in total, 85–95% of it cached input.
- New output: ~0.5–2M tokens.
- Measure milestone 1 with `/cost` and scale from there.

## Risks

- **Stream-json details change between CLI versions:** tolerant parser, version check, re-record fixtures on each
  upgrade.
- **Session JSONL format is internal:** read-only, cached, recovers from parse errors.
- **Memory with many sessions:** process pool and idle shutdown.
- **Long chats:** `ListView` recycling, and re-parse only the streaming tail.
- **Trademarks:** keep the no-affiliation rules in "Name and lore". Check Anthropic's brand guidelines before any
  public release.

## Decisions made

- md4c: system package (`md4c` on Arch, `libmd4c-dev` on Debian), not vendored. It is small and widely packaged.
- KF6: optional. KSyntaxHighlighting is used when found (`CANALIS_HIGHLIGHTING=ON`, the default); without it, code
  blocks are plain text. Nothing else needs KF6.

- Permissions (milestone 3): a prompt sits on its tool card, not in a dialog. "Always allow" hands the CLI's own
  `permission_suggestions` back as `updatedPermissions`, and the card lists everything that will do. When the CLI
  offers none, the app keeps a rule for that tool until the session ends; never for Bash or plan approval.
- Bypass mode: the CLI only accepts it if launched with `--allow-dangerously-skip-permissions`. Canalis adds that
  flag only after the user confirms a warning, by restarting the session with `--resume`. Not possible mid-turn.
- Diffs: unified only, computed from the Edit/MultiEdit/Write input (the file on disk is not read). Side by side
  is deferred: tool inputs are snippets, where unified reads better.

- History (milestone 4): the CLI's transcripts are read-only (`docs/history.md`). Summaries are cached in SQLite
  at `~/.local/share/canalis/history.sqlite`, with FTS5 search over titles, prompts and replies. The same file
  keeps app-side renames, the one thing in it that is not a cache. "Delete" moves the transcript (and its
  subagent folder) to the desktop trash after a confirmation, so it can be restored.
- Chats start their `claude` process on the first message, not when opened. New chats and forks get their ID up
  front (`--session-id`), so the sidebar can track them before the CLI writes anything.
- Process pool: at most 4 processes (`--max-live`), idle ones close after 15 minutes (`--idle-minutes`). Past the
  limit, the least recently used idle chat closes; a busy chat or one waiting for a permission answer never does.
  The next message resumes it with `--resume`. Both numbers move to the settings page in milestone 6.
- Subagent calls in past chats come from `<session>/subagents/` and are nested in their Agent card, as live.

## Open decisions

- Whether WebEngine artifacts are in v1.
