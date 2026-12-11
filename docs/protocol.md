# The `claude` stream-json protocol, as Canalis uses it

Verified on 10 Dec 2026 against `claude` **2.1.341**, with real runs (fixtures in `tests/fixtures/`). Cross-checked
with the open-source Python Agent SDK (`claude-agent-sdk-python`, `_internal/query.py`,
`_internal/message_parser.py`, `_internal/transport/subprocess_cli.py`).

Examples below are real lines from the fixtures. Long values are cut with `…`. Personal data was replaced by
`tools/sanitize_fixtures.py`.

## Launch

```
claude -p --input-format stream-json --output-format stream-json --verbose \
       --include-partial-messages --permission-prompt-tool stdio \
       [--resume <session-id>] [--model <alias-or-id>] [--permission-mode <mode>]
```

- The process lives for the whole session. Each stdin line and each stdout line is one JSON object.
- Closing stdin ends the session: the CLI finishes, then exits with code 0.
- `--verbose` is required with `stream-json` output.
- `--permission-prompt-tool stdio` is **not listed in `claude --help`** but works. It is what the Python SDK sends
  (`permission_prompt_tool_name="stdio"`). Help lists `--permission-prompts host|none` instead (default `host`).
  Both seem to lead to the same `can_use_tool` requests; we pass the SDK's flag.
- Permission modes in 2.1.341 help: `acceptEdits`, `auto`, `bypassPermissions`, `manual`, `dontAsk`, `plan`.
  The session reports `default` when none is given.
- The SDK adds `--await-initialize` on resume (the CLI then exits unless the first line is `initialize`). Canalis
  does not use it yet; resume worked without it.

## Messages we send (stdin)

### `control_request` / `initialize` (first line)
```json
{"request":{"hooks":null,"subtype":"initialize"},"request_id":"canalis_1","type":"control_request"}
```
Optional fields from the SDK: `agents`, `excludeDynamicSections`, `systemPromptSnapshot`, `skills`,
`forwardSubagentText`. Our request IDs are `canalis_<n>`.

### `user` (a prompt)
```json
{"message":{"content":"Reply with exactly: hello channel","role":"user"},"parent_tool_use_id":null,"session_id":"default","type":"user"}
```
`content` can also be a list of content blocks (text, image). `session_id` is ignored; `"default"` like the SDK.
The SDK can add `"client_composed": true` so `@path` mentions and slash commands are not expanded (CLI ≥ 2.1.248).

### `control_response` to `can_use_tool` (permission answer)
Allow. `updatedInput` is required; send the original input to keep it unchanged:
```json
{"response":{"request_id":"6aec0c51-7203-415a-8280-e31fd5f8831d","response":{"behavior":"allow","updatedInput":{"content":"ok","file_path":"/home/user/…/out.txt"}},"subtype":"success"},"type":"control_response"}
```
Deny. `message` must not be empty (it becomes the tool result and the API refuses empty content). Optional
`"interrupt": true` also stops the turn:
```json
{"response":{"request_id":"6588d0c4-b5db-4be7-bad5-7f0430bce047","response":{"behavior":"deny","message":"The user denied this tool call."},"subtype":"success"},"type":"control_response"}
```
"Always allow": the same allow, plus `updatedPermissions` holding the request's `permission_suggestions` unchanged.
The CLI applies them: rules with `destination` `localSettings` are written to `<git root>/.claude/settings.local.json`
(the git root, not the cwd), `session` ones last until exit, and `setMode` switches the mode (a `system/status`
with the new `permissionMode` follows). Verified live in `g_bash`:
```json
{"response":{"request_id":"be181349-…","response":{"behavior":"allow","updatedInput":{"command":"touch made-by-bash.txt","description":"…"},"updatedPermissions":[{"behavior":"allow","destination":"localSettings","rules":[{"ruleContent":"touch made-by-bash.txt","toolName":"Bash"}],"type":"addRules"},{"destination":"session","directories":["/home/user/…/spike-sandbox"],"type":"addDirectories"},{"destination":"session","mode":"acceptEdits","type":"setMode"}]},"subtype":"success"},"type":"control_response"}
```
One "always allow" can do several things at once (here: a rule, folder access and accept-edits mode). Canalis
lists every part under the button.

For a control request we cannot handle, answer with an error so the CLI does not wait:
```json
{"type":"control_response","response":{"subtype":"error","request_id":"<id>","error":"Canalis does not support hook_callback"}}
```

### Other control requests (from the SDK; `interrupt` and `set_permission_mode` verified live)
| subtype | fields |
|---|---|
| `interrupt` | none. Answered with `{"still_queued":[]}` before the turn's `result` (`k_cancel`). |
| `set_model` | `model` (string or null for default) |
| `set_permission_mode` | `mode`. Answered with `{"mode":"…"}`. See "Permission modes" below. |
| `mcp_status`, `get_context_usage` | none |
| `mcp_reconnect`, `mcp_toggle`, `rewind_files`, `stop_task` | see SDK `query.py` |

## Messages we receive (stdout)

Order in a simple turn (fixture `a_text`):
`control_response`(initialize) → `system/init` → `system/status` → `stream_event` × n (with one `assistant` in the
middle) → `rate_limit_event` → `result`.

### `control_response` (answer to our request)
`{"type":"control_response","response":{"subtype":"success"|"error","request_id":"canalis_1","response":{…},"error":"…"}}`

The `initialize` answer is large (~41 KB here). Keys of `response.response`: `account` (email, organization,
subscriptionType: **personal data**), `agents`, `available_output_styles`, `capabilities`,
`claude_code_version`, `commands` (slash commands with descriptions and argument hints), `current_permission_mode`,
`models` (value, resolvedModel, displayName, description, supportedEffortLevels…), `output_style`, `pid`,
`session_state`, `fast_mode_state`, remote-control flags and more. The outer `response` also has
`pending_permission_requests` and `pending_user_dialog_requests`. Useful later for the model and slash-command
pickers.

### `system` / `init`
```json
{"type":"system","subtype":"init","cwd":"/home/user/Projects/Canalis/.scratch/spike-sandbox","session_id":"643ab9da-d969-4b74-8b46-3353e1897e01","tools":["Task","AskUserQuestion","Bash","…"],"mcp_servers":[{"name":"plugin:playwright:playwright","status":"pending","source":"plugin"}],"model":"claude-haiku-5-5","permissionMode":"default","slash_commands":["orchestrate","…"],"terminal_slash_commands":["doctor","…"],"apiKeySource":"none","claude_code_version":"2.1.341","output_style":"default","agents":["builder","…"],"skills":["…"],"plugins":[…],"capabilities":[…],"uuid":"…","memory_paths":{…},"original_cwd":"…","additional_directories":[],"fast_mode_state":"off","written_at":"…"}
```
`tools` and `slash_commands` are lists of strings. → `SessionStarted`.

### Other `system` subtypes
- `status`: `{"type":"system","subtype":"status","status":"requesting",…}` before each API call (skipped).
  When the permission mode changes it carries `"permissionMode":"acceptEdits"` → `PermissionModeChanged`.
- `thinking_tokens`: `{"type":"system","subtype":"thinking_tokens","estimated_tokens":50,"estimated_tokens_delta":50,…}`
  while hidden thinking runs. Could drive a "thinking…" indicator.
- `task_started`, `task_progress`, `task_updated`, `task_notification`: seen live around a subagent call (`h_agent`),
  with `tool_use_id` of the `Agent` call. Skipped: the subagent's own messages carry the same information.
- From the SDK, not seen live: hook events (with `--include-hook-events`), `mirror_error`, `session_state_changed`.

### Permission modes
Probed live on 2.1.341 with `set_permission_mode` (no model calls):
- `default`, `acceptEdits`, `plan`, `auto`, `dontAsk` are accepted. `manual` is accepted and reported as `default`.
- `bypassPermissions` is refused unless the CLI was launched with `--allow-dangerously-skip-permissions` (or
  `--dangerously-skip-permissions`): `"Cannot set permission mode to bypassPermissions because the session was not
  launched with --dangerously-skip-permissions"`. Canalis adds the `--allow-…` flag only after the user confirms
  bypass, by restarting with `--resume`.
- Changes are confirmed by the control response and, except back to `default`, by a `system/status` line.
- The starting mode is `current_permission_mode` in the initialize response.

### Subagents (`h_agent`)
- The tool is called `Agent` in 2.1.341 (`Task` in older versions and the SDK docs). Input: `description`,
  `prompt`, `subagent_type`.
- The subagent's messages come as whole `assistant`/`user` messages with `parent_tool_use_id` set to the `Agent`
  call. They are **not** streamed as `stream_event`s, so text blocks in them are the only copy of its text.
- The `Agent` tool result wraps the report in a frame: a notice ending in `The report follows:`, the report indented
  by two spaces, then `agentId: …` and `<usage>subagent_tokens: N\ntool_uses: N\nduration_ms: N</usage>`.
  Canalis shows the report and turns the usage into a one-line note; any other shape is shown unchanged.

### `stream_event` (with `--include-partial-messages`)
Raw Anthropic API stream events, wrapped. Top level also has `session_id`, `parent_tool_use_id`, `uuid`,
`api_message_id`; `message_start` adds `ttft_ms`; thinking events add `"thinking_display":"updates"`.
```json
{"type":"stream_event","event":{"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"Done"}},"session_id":"643ab9da-…","parent_tool_use_id":null,"uuid":"…","api_message_id":"msg_011ChtQYRHYcuxjbwyxa7N7i"}
```
`event.type`: `message_start`, `content_block_start`, `content_block_delta`, `content_block_stop`, `message_delta`
(has `stop_reason` and usage), `message_stop`.
Delta types seen: `text_delta` (`text`), `thinking_delta` (`thinking`, plus `estimated_tokens`),
`input_json_delta` (`partial_json`, tool input in pieces), `signature_delta`.
→ `TextDelta` / `ThinkingDelta` from `text_delta` / `thinking_delta`; others ignored.

### `assistant`
The full content block, sent **once per content block** (not once per API message): several `assistant` lines can
share one `message.id`. Arrives right after the block's last delta, before its `content_block_stop`.
```json
{"type":"assistant","message":{"model":"claude-haiku-5-5","id":"msg_011ChtQYMXKvW12eCpdockCE","type":"message","role":"assistant","content":[{"type":"tool_use","id":"toolu_01CCCUmJJMWfgWxWm218Y2f7","name":"Write","input":{"file_path":"/home/user/…/out.txt","content":"ok"},"caller":{"type":"direct"}}],"stop_reason":null,"usage":{…}},"parent_tool_use_id":null,"session_id":"…","uuid":"…","timestamp":"…","request_id":"req_…"}
```
Block types: `text`, `thinking` (`thinking`, `signature`), `tool_use`, and from the SDK `server_tool_use`,
`advisor_tool_result`. A top-level `error` field marks a failed API call.
→ `ToolUseStarted` from `tool_use` (complete input). Text and thinking come from the deltas instead, so they are
not emitted twice.

### `user`
Tool results, and notes the CLI injects:
```json
{"type":"user","message":{"role":"user","content":[{"tool_use_id":"toolu_01CCCUmJJMWfgWxWm218Y2f7","type":"tool_result","content":"File created successfully at: /home/user/…/out.txt …"}]},"parent_tool_use_id":null,"session_id":"…","uuid":"…","timestamp":"…","tool_use_result":{"type":"create","filePath":"/home/user/…/out.txt","content":"ok","structuredPatch":[],"originalFile":null,"userModified":false},"tool_result_meta":[…]}
```
- `content` is a string or a list of blocks; `is_error: true` on failures and denials.
- `tool_use_result` is a structured, tool-specific result (for Write: `structuredPatch`, `originalFile`). Useful for
  the diff view in milestone 3.
- After an interrupt: `{"type":"user","message":{"role":"user","content":[{"type":"text","text":"[Request interrupted by user]"}]},…}`.
→ `ToolResult` for each `tool_result` block; other user content is skipped.

### `control_request` / `can_use_tool` (permission prompt)
```json
{"type":"control_request","request_id":"6aec0c51-7203-415a-8280-e31fd5f8831d","request":{"subtype":"can_use_tool","tool_name":"Write","display_name":"Write","input":{"file_path":"/home/user/…/out.txt","content":"ok"},"description":"out.txt","permission_suggestions":[{"type":"setMode","mode":"acceptEdits","destination":"session"}],"tool_use_id":"toolu_01CCCUmJJMWfgWxWm218Y2f7"}}
```
- The CLI's `request_id` is a UUID. It arrives **after** the `assistant` tool_use for the same `tool_use_id`.
- SDK lists more optional fields: `agent_id`, `blocked_path`, `decision_reason`, `title`.
- Other CLI→host subtypes from the SDK: `hook_callback`, `mcp_message` (SDK MCP servers). Canalis answers them with
  an error.
→ `PermissionRequested`.

### `control_cancel_request`
`{"type":"control_cancel_request","request_id":"…"}`: the CLI no longer needs an answer. Seen live (`k_cancel`):
an `interrupt` while a `can_use_tool` prompt was open withdrew it. → `PermissionCancelled`; the card shows
"Cancelled" and the request is never answered.

### `rate_limit_event`
```json
{"type":"rate_limit_event","rate_limit_info":{"status":"allowed","resetsAt":1796937600,"rateLimitType":"five_hour","overageStatus":"rejected","isUsingOverage":false,"unifiedWindows":{"five_hour":{"utilization":0.11,"resetsAt":1796937600,"status":"allowed"},"seven_day":{"utilization":0.22,…}}},"uuid":"…","session_id":"…"}
```
Once per API call. Skipped now; good for a usage meter later.

### `result` (end of one user turn)
```json
{"type":"result","subtype":"success","is_error":false,"result":"Done. I created …","stop_reason":"end_turn","session_id":"643ab9da-…","total_cost_usd":0.00334062,"duration_ms":1723,"duration_api_ms":1545,"num_turns":2,"usage":{"input_tokens":4,"output_tokens":138,"cache_read_input_tokens":39062,"cache_creation_input_tokens":14403,…},"modelUsage":{"claude-haiku-5-5":{…,"costUSD":…,"contextWindow":1000000}},"permission_denials":[],"terminal_reason":"completed","subagent_stats":{…},"ttft_ms":946,"uuid":"…",…}
```
Interrupted turn:
```json
{"type":"result","subtype":"error_during_execution","is_error":true,"stop_reason":null,"terminal_reason":"aborted_streaming","total_cost_usd":0.00262527,"usage":{"input_tokens":0,"output_tokens":0,…},"errors":["[ede_diagnostic] result_type=user last_content_type=n/a stop_reason=null"],"num_turns":2,…}
```
→ `TurnFinished`. Note: on interrupt, `usage` is all zeros but `total_cost_usd` is not.

## Behaviour seen in the recordings

| Scenario | Fixture | What happened |
|---|---|---|
| Plain answer | `a_text` | 1 API call, text in one delta, cost $0.0029 |
| Read | `b_read` | No permission prompt (Read inside cwd is allowed). Model called Read twice. Hidden thinking: empty `thinking_delta`s |
| Write, allowed | `c_write_allow` | `assistant` tool_use → `can_use_tool` → our allow → `user` tool_result → text. File written |
| Write, denied | `c_write_deny` | Our deny message came back verbatim as an `is_error` tool_result; model replied "denied." |
| Interrupt | `d_interrupt` | SIGINT → `interrupt` request → `[Request interrupted by user]` user message → `result` `error_during_execution` |
| Resume | `e_resume` | `--resume <id of a_text>`: same `session_id`, model recalled "hello channel" |
| Bash, always allow | `g_bash` | `ls -1` ran without a prompt; `touch` prompted with 3 suggestions; "always" applied them and the mode became `acceptEdits` |
| Edit | `g_edit` | Read, then Edit with `old_string`/`new_string`/`replace_all`; prompt suggested `setMode acceptEdits` |
| Subagent | `h_agent` | `Agent` call; the subagent's Bash call and result came with `parent_tool_use_id`; no prompt for `ls` |
| Deny with reason | `i_deny_reason` | Our message came back word for word as the `is_error` tool result, and the model quoted it |
| Plan mode | `j_plan` | `--permission-mode plan`: ToolSearch, a Write to `~/.claude/plans/…` (no prompt), then `ExitPlanMode` with `plan` → `can_use_tool` without suggestions; denied with a reason |
| Cancel | `k_cancel` | Interrupt while a Write prompt was open → `control_cancel_request`, interrupt ack, `result` `error_during_execution` |

## Surprises

1. `--permission-prompt-tool stdio` works but is missing from `--help`.
2. One `assistant` message per content block, not per API message.
3. Ordering is loose: in `b_read` the second tool_result arrived before that API message's
   `content_block_stop`/`message_delta`. Don't rely on stream_event order around full messages.
4. Thinking is hidden for this setup: `thinking_delta` text is empty, with `estimated_tokens` only.
5. Milestone 1 saw no `control_response` to `interrupt` before the turn's `result`. In milestone 3 (`k_cancel`) it
   arrived before the `result`: `{"still_queued":[]}`.
6. The initialize answer contains the account email and organization.
7. The `result` of an interrupted turn has zero usage but a non-zero cost.
8. "Always allow" with a `localSettings` rule writes into the git root's `.claude/settings.local.json`. For
   recordings inside this repo that is the repo's own (local, untracked) file: delete the rule afterwards.
9. In plan mode the CLI writes the plan to `~/.claude/plans/` with Write, without a prompt.

## Still unknown

- Whether `system/init` waits for the first user message (we always send both at once).
- Live shapes of `set_model`, `hook_callback`, `compact_boundary`, and subagent text (the `h_agent` subagent only
  called a tool).
- How to answer `AskUserQuestion` from a host (its card shows the questions; answering is not built yet).
- Visible thinking: which setting makes `thinking_delta` carry text.
- Exit behaviour on auth failure or a bad `--resume` ID.
- How images in `user` content blocks must be shaped (milestone 5).
