#!/usr/bin/env bash
# Start the managed OpenCode background server on a dedicated port.
#
# Idempotent: safe to call from the container entrypoint, postStartCommand, or
# by hand. The server is the official `opencode service` daemon, so status and
# lifecycle are available through `opencode service status|restart|stop`.
set -u

PORT="${OPENCODE_SERVER_PORT:-4001}"
BIND_HOST="${OPENCODE_SERVER_HOST:-127.0.0.1}"

log() { printf '[opencode-server] %s\n' "$*"; }

if [ "${OPENCODE_SERVER_ENABLED:-1}" = "0" ]; then
    log "disabled (OPENCODE_SERVER_ENABLED=0)"
    exit 0
fi

if ! command -v opencode >/dev/null 2>&1; then
    log "opencode not found; skipping background server"
    exit 0
fi

# Keep the managed-service settings in sync with the requested port/hostname.
# These live in the OpenCode config dir (shared with the host in this
# devcontainer), so only write when the value actually changes.
current_port="$(opencode service get port 2>/dev/null || true)"
if [ "$current_port" != "$PORT" ]; then
    if opencode service set port "$PORT" >/dev/null 2>&1; then
        log "service port set to $PORT"
    else
        log "warning: could not persist service port $PORT"
    fi
fi

current_host="$(opencode service get hostname 2>/dev/null || true)"
if [ "$current_host" != "$BIND_HOST" ]; then
    if opencode service set hostname "$BIND_HOST" >/dev/null 2>&1; then
        log "service hostname set to $BIND_HOST"
    else
        log "warning: could not persist service hostname $BIND_HOST"
    fi
fi

status="$(opencode service status 2>/dev/null || true)"
if printf '%s' "$status" | grep -Eq '^https?://'; then
    log "already running at $status"
else
    log "starting on ${BIND_HOST}:${PORT}"
    if ! opencode service start; then
        log "error: failed to start the OpenCode background server"
        exit 1
    fi
fi

# The service manager creates and stores a password on first start.
check_host="$BIND_HOST"
case "$check_host" in
    0.0.0.0) check_host="127.0.0.1" ;;
    ::) check_host="[::1]" ;;
esac
url="http://${check_host}:${PORT}/"

for _ in $(seq 1 30); do
    if curl -fsS -o /dev/null "$url" 2>/dev/null; then
        log "ready: http://${BIND_HOST}:${PORT}/"
        log "password: $(opencode service get password 2>/dev/null || echo '(unavailable)')"
        exit 0
    fi
    sleep 0.5
done

log "warning: server did not answer at $url yet (it may still be starting)"
exit 0
