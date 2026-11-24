#!/usr/bin/env bash
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
compose_file="$here/docker-compose.yml"
override_file="$here/.generated/docker-compose.local.override.yml"

if ! docker compose version >/dev/null 2>&1; then
  echo "docker compose plugin is required" >&2
  exit 1
fi

bash "$here/scripts/generate-local-override.sh"
bash "$here/scripts/probe-host-tools.sh"

compose_args=(-f "$compose_file")
if [ -f "$override_file" ]; then
  compose_args+=(-f "$override_file")
fi

docker compose "${compose_args[@]}" up -d --build

echo "started compose service 's5-dev'"
echo "shell: docker compose ${compose_args[*]} exec s5-dev zsh"
