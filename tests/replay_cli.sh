#!/bin/sh
# Stand-in for the `claude` CLI in tests: prints a recorded stdout fixture, then waits for stdin
# to close, like the real CLI does in stream-json mode. Arguments are ignored.
# CANALIS_REPLAY_FIXTURE: path to a *.out.ndjson file.
cat "$CANALIS_REPLAY_FIXTURE" || exit 3
cat > /dev/null
