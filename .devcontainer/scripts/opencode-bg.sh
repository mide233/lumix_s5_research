#!/usr/bin/env bash
# Launch OpenCode against the managed background server on port 4001 instead
# of starting a private, per-shell server.
#
# Usage:
#   opencode-bg                 # interactive TUI
#   opencode-bg --continue      # any normal opencode flags are forwarded
#   opencode-bg models          # non-interactive subcommands work too
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

start_script="$SCRIPT_DIR/start-opencode-server.sh"
if [ ! -x "$start_script" ] && [ -x /usr/local/bin/start-opencode-server.sh ]; then
    start_script="/usr/local/bin/start-opencode-server.sh"
fi

if [ -x "$start_script" ]; then
    "$start_script" >/dev/null 2>&1 || true
fi

url="$(opencode service status 2>/dev/null | grep -Eom1 'https?://[^[:space:]]+' || true)"
if [ -z "$url" ]; then
    printf 'opencode-bg: the background server is not running\n' >&2
    printf 'opencode-bg: try: opencode service start\n' >&2
    exit 1
fi

# Connecting to a wildcard bind address is not portable; use loopback instead.
url="$(printf '%s' "$url" | sed -e 's#^http://0\.0\.0\.0:#http://127.0.0.1:#' -e 's#^http://\[::\]:#http://[::1]:#')"

password="$(opencode service get password 2>/dev/null || true)"
if [ -n "$password" ]; then
    export OPENCODE_PASSWORD="$password"
    export OPENCODE_SERVER_PASSWORD="$password"
fi

exec opencode --server "$url" "$@"
