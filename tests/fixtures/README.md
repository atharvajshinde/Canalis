# Fixtures

Real `claude` stream-json sessions, recorded with `canalis-spike --record`. Each scenario has two files:

- `<name>.in.ndjson`: what Canalis wrote to the CLI's stdin.
- `<name>.out.ndjson`: what the CLI wrote to stdout.

Recorded on 10 Dec 2026 with `claude` 2.1.341, model `haiku` (claude-haiku-5-5), in `.scratch/spike-sandbox/`
(which holds `notes.txt` with `signal-to-noise: 42`). Then cleaned with:

```
tools/sanitize_fixtures.py .scratch/spike/rec tests/fixtures
```

Never hand-edit these files. To re-record (for example after a CLI upgrade), run the commands below, sanitize, and
update `tests/test_parser.cpp` and `docs/protocol.md` where the output changed.

```
S=.scratch/spike-sandbox R=.scratch/spike/rec
build/canalis-spike --cwd $S --model haiku --record $R/a_text "Reply with exactly: hello channel" </dev/null
build/canalis-spike --cwd $S --model haiku --record $R/b_read "Use the Read tool on notes.txt, then reply with only the number in it." </dev/null
echo y | build/canalis-spike --cwd $S --model haiku --record $R/c_write_allow "Use the Write tool to create out.txt containing exactly: ok. Then reply done."
echo n | build/canalis-spike --cwd $S --model haiku --record $R/c_write_deny "Use the Write tool to create out2.txt containing exactly: ok. If it is denied, reply: denied."
timeout -s INT 3 build/canalis-spike --cwd $S --model haiku --record $R/d_interrupt "Count from 1 to 5000, one number per line, no other text." </dev/null
build/canalis-spike --cwd $S --model haiku --resume <session id from a_text> --record $R/e_resume "What exact phrase did you reply with last time? Reply with only that phrase." </dev/null
build/canalis-spike --cwd $S --model haiku --record $R/f_markdown "Reply with a short markdown sample and no other text: a level-2 heading, a paragraph with bold, italic, inline code and a link to https://example.com, a bullet list with one nested item, a numbered list, a 3-column table with 2 rows, a blockquote, and a fenced python code block of about 8 lines." </dev/null
```

Milestone 3 fixtures (recorded 11 Dec 2026, same CLI and model, into `.scratch/m3/rec`). The spike reads one answer
per permission prompt from stdin: `y` allow once, `a` always allow, `n <reason>` deny. Put back `poem.txt` first
(`printf 'the channel is open\nthe noise is loud\nthe message gets through\n' > $S/poem.txt`). After `g_bash`,
remove the `Bash(touch …)` rule the CLI wrote to the repo's `.claude/settings.local.json` (see `docs/protocol.md`).

```
S=.scratch/spike-sandbox R=.scratch/m3/rec
printf 'a\n' | build/canalis-spike --cwd $S --model haiku --record $R/g_bash "Run these two Bash commands, one call each: first 'ls -1', then 'touch made-by-bash.txt'. Then reply: done."
printf 'y\n' | build/canalis-spike --cwd $S --model haiku --record $R/g_edit "Read poem.txt, then use the Edit tool to change the line 'the noise is loud' to 'the signal is clear'. Then reply: done."
printf 'y\ny\n' | build/canalis-spike --cwd $S --model haiku --record $R/h_agent "Use the Task tool with subagent_type general-purpose. Ask the subagent to count the .txt files in this folder by running the Bash command 'ls *.txt | wc -l' and to report the number. Then reply with only that number."
printf 'n Keep that file, it is the test record.\n' | build/canalis-spike --cwd $S --model haiku --record $R/i_deny_reason "Delete out.txt with the Bash command 'rm out.txt'. If it is denied, reply with the reason you were given, word for word."
printf 'n Not now, just the plan.\n' | build/canalis-spike --cwd $S --model haiku --permission-mode plan --record $R/j_plan "Make a short plan (3 steps) for adding a line 'gain: 3' to notes.txt, then present it for approval with ExitPlanMode. Do not edit anything."
(sleep 25) | timeout -s INT 12 build/canalis-spike --cwd $S --model haiku --record $R/k_cancel "Use the Write tool to create out3.txt containing exactly: ok. Then reply done."
tools/sanitize_fixtures.py .scratch/m3/rec tests/fixtures
```

Used by: `test_parser` (all), `test_markdown` and `test_chat` / `test_ui` (through `FakeBackend`), and
`canalis --fake <names>` for UI work. `f_markdown` was added on 10 Dec 2026 (milestone 2) for markdown rendering; `g_`–`k_` on 11 Dec 2026
(milestone 3) for tool cards and permissions. The 6 milestone 3 recordings cost about $0.11 list price in total
(CLI-reported; `j_plan` alone $0.093).

Delete `$S/out.txt` before `c_write_allow`, or the Write may need a Read first.
