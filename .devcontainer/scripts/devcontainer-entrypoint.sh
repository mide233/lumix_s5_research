#!/usr/bin/env bash
# Container entrypoint: start the OpenCode background server, then hand off to
# the compose command (the long-running keep-alive loop).
set -u

log() { printf '[devcontainer] %s\n' "$*"; }

start_script="/usr/local/bin/start-opencode-server.sh"
if [ ! -x "$start_script" ] && [ -x /work/.devcontainer/scripts/start-opencode-server.sh ]; then
    start_script="/work/.devcontainer/scripts/start-opencode-server.sh"
fi

if [ -x "$start_script" ]; then
    "$start_script" || log "warning: OpenCode background server did not start cleanly"
else
    log "warning: start-opencode-server.sh not found; skipping background server"
fi

if [ "$#" -gt 0 ]; then
    exec "$@"
fi
exec sleep infinity
