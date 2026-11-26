#!/usr/bin/env bash

set -eu

installed_tools=""
kept_tools=""
skipped_tools=""
manifest_path="/work/.devcontainer/.generated/host-tools.manifest"

if [ ! -f "$manifest_path" ]; then
    printf 'Warning: host tools manifest not found at %s\n' "$manifest_path" >&2
fi

if ! command -v npm >/dev/null 2>&1; then
    printf 'Warning: npm is not available in the container, skipping host tool bootstrap.\n' >&2
    exit 0
fi

# With network_mode: host the container inherits the host hostname, but Docker
# does not add it to /etc/hosts. sudo then prints "unable to resolve host" on
# every call. Add the entry once so later sudo calls stay quiet.
fix_hostname_resolution() {
    local host=""
    host=$(hostname 2>/dev/null || true)
    [ -n "$host" ] || return 0

    if getent hosts "$host" >/dev/null 2>&1; then
        return 0
    fi

    sudo -n sh -c "printf '127.0.1.1 %s\n' '$host' >> /etc/hosts" 2>/dev/null || true
}

fix_hostname_resolution

add_item() {
    local current_list="$1"
    local item="$2"

    if [ -z "$current_list" ]; then
        printf '%s' "$item"
    else
        printf '%s\n%s' "$current_list" "$item"
    fi
}

install_tool() {
    local tool_name="$1"
    local package_name="$2"

    if [ ! -f "$manifest_path" ]; then
        skipped_tools=$(add_item "$skipped_tools" "$tool_name (host manifest missing)")
        return 0
    fi

    local manifest_line=""
    local version=""

    manifest_line=$(grep -m 1 -E "^${tool_name}=" "$manifest_path" 2>/dev/null || true)
    if [ -z "$manifest_line" ]; then
        return 0
    fi

    version=${manifest_line#*=}
    case "$version" in
        ""|absent|unparseable)
            # Not installed on the host, or the host version could not be read.
            # Nothing to mirror in the container; stay quiet.
            return 0
            ;;
    esac

    if ! printf '%s' "$version" | grep -Eq '^(v)?[0-9]+([.][0-9]+)*([-.][0-9A-Za-z]+)*$'; then
        printf 'Warning: skipping %s because host version "%s" is not a version\n' "$tool_name" "$version" >&2
        skipped_tools=$(add_item "$skipped_tools" "$tool_name (host version unparseable)")
        return 0
    fi
    version=${version#v}

    # The image already ships OpenCode. Keep the pinned image build instead of
    # replacing it with the host version on every container creation: the
    # `@opencode/cli` postinstall step fails in restricted networks and the
    # image already provides a working server. Set
    # BOOTSTRAP_OPENCODE_UPGRADE=1 to force the host version.
    if [ "$tool_name" = "opencode" ] && command -v opencode >/dev/null 2>&1; then
        local installed_version=""
        installed_version=$(opencode --version 2>/dev/null | grep -Eo 'v?[0-9]+([.][0-9]+)*([-.][0-9A-Za-z]+)*' | head -1 || true)
        installed_version=${installed_version#v}

        if [ -z "$installed_version" ]; then
            printf 'Warning: opencode is installed but its version could not be read; leaving it untouched\n' >&2
            skipped_tools=$(add_item "$skipped_tools" "$tool_name (installed, version unreadable)")
            return 0
        fi

        if [ "$installed_version" = "$version" ]; then
            kept_tools=$(add_item "$kept_tools" "$tool_name@$version (preinstalled)")
            return 0
        fi

        if [ "${BOOTSTRAP_OPENCODE_UPGRADE:-0}" != "1" ]; then
            kept_tools=$(add_item "$kept_tools" "$tool_name@$installed_version (image version; set BOOTSTRAP_OPENCODE_UPGRADE=1 to match host $version)")
            return 0
        fi

        printf 'Warning: upgrading OpenCode from %s to host version %s\n' "$installed_version" "$version" >&2
    fi

    if [ "$tool_name" = "opencode" ]; then
        if sudo npm install -g "$package_name@$version" --allow-scripts=@opencode/cli; then
            installed_tools=$(add_item "$installed_tools" "$tool_name@$version")
        else
            skipped_tools=$(add_item "$skipped_tools" "$tool_name (install failed for $version)")
        fi
    else
        if sudo npm install -g "$package_name@$version"; then
            installed_tools=$(add_item "$installed_tools" "$tool_name@$version")
        else
            skipped_tools=$(add_item "$skipped_tools" "$tool_name (install failed for $version)")
        fi
    fi
}

resolve_opencode_package() {
    local version=""
    local manifest_line=""

    if [ ! -f "$manifest_path" ]; then
        printf 'opencode-ai'
        return 0
    fi

    manifest_line=$(grep -m 1 -E '^opencode=' "$manifest_path" 2>/dev/null || true)
    if [ -z "$manifest_line" ]; then
        printf 'opencode-ai'
        return 0
    fi

    version=${manifest_line#*=}
    version=${version#v}

    case "$version" in
        ""|absent|unparseable)
            printf 'opencode-ai'
            return 0
            ;;
    esac

    local major=""
    major=$(printf '%s' "$version" | cut -d. -f1)

    if [ -n "$major" ] && [ "$major" -ge 2 ] 2>/dev/null; then
        printf '@opencode/cli'
    else
        printf 'opencode-ai'
    fi
}

install_tool "codex" "@openai/codex"
install_tool "claude" "@anthropic-ai/claude-code"
install_tool "opencode" "$(resolve_opencode_package)"
install_tool "lark-cli" "@larksuite/cli"

printf 'Bootstrap summary:\n'
if [ -n "$installed_tools" ]; then
    printf 'Installed:\n%s\n' "$installed_tools"
else
    printf 'Installed: none\n'
fi

if [ -n "$kept_tools" ]; then
    printf 'Kept:\n%s\n' "$kept_tools"
fi

if [ -n "$skipped_tools" ]; then
    printf 'Skipped:\n%s\n' "$skipped_tools"
else
    printf 'Skipped: none\n'
fi

exit 0
