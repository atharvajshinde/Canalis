# Canalis

*Canalis*: Latin for "channel", after Claude Shannon's information theory.

A native Linux desktop app for AI agents, built with Qt 6 and C++20. Its first backend drives the official `claude` CLI (Claude Code)
through its headless stream-json mode, so it reuses your existing login, sessions, MCP servers and settings.

Status: milestone 2 (MVP chat) done: one session, streaming markdown, Stop. See `PLAN.md` and `docs/protocol.md`.

Requires: Linux, Qt 6.8+ (developed on 6.12) with Qt Quick, CMake 3.24+, md4c, a logged-in `claude` CLI.
Optional: KSyntaxHighlighting (KF6) for coloured code blocks. Without it, code blocks are plain.
On Arch/CachyOS: `pacman -S qt6-declarative md4c syntax-highlighting`.

```
cmake -S . -B build && cmake --build build -j
ctest --test-dir build              # no live claude calls
build/canalis --cwd ~/some/project  # real session
build/canalis --fake b_read,f_markdown   # replay recorded fixtures, no claude needed
```

Keys: Enter sends, Shift+Enter adds a line, Esc stops the running turn.

Canalis is an independent project, not affiliated with or endorsed by Anthropic. "Claude" and "Claude Code"
are Anthropic's trademarks, used here only to say what Canalis works with.

All rights reserved. See `LICENSE`.
