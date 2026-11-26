#!/usr/bin/env bash
# Install the heavy, workspace-local reverse-engineering tools that are not
# baked into the image:
#
#   - Ghidra 12.2 PUBLIC (with the JDK 25 already installed by the Dockerfile)
#   - QEMU 8.2.2 source + patched pvc03v build
#
# Both live under tools_re/, which is bind-mounted from the host, so they
# survive container rebuilds. The script is idempotent: existing installs are
# left untouched. Run it after a fresh container or a workspace migration:
#
#   bash .devcontainer/scripts/provision-re-tools.sh            # both
#   bash .devcontainer/scripts/provision-re-tools.sh --ghidra   # Ghidra only
#   bash .devcontainer/scripts/provision-re-tools.sh --qemu     # QEMU only
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/../.." && pwd)"
tools_dir="$repo_root/tools_re"

do_ghidra=1
do_qemu=1
for arg in "$@"; do
    case "$arg" in
        --ghidra) do_qemu=0 ;;
        --qemu) do_ghidra=0 ;;
        --all) do_ghidra=1; do_qemu=1 ;;
        -h|--help)
            sed -n '2,16p' "$0"
            exit 0
            ;;
        *)
            printf 'provision-re-tools: unknown argument: %s\n' "$arg" >&2
            exit 2
            ;;
    esac
done

log() { printf '[re-tools] %s\n' "$*"; }

check_java() {
    local major
    major="$(java -XshowSettings:properties -version 2>&1 | awk -F'= ' '/java.specification.version/{print $2; exit}' || true)"
    if [ -z "$major" ]; then
        log "warning: could not determine the Java version; Ghidra 12.2 needs JDK 25"
        return 0
    fi
    if [ "${major%%.*}" -lt 25 ]; then
        log "warning: Java $major is active but Ghidra 12.2 needs JDK 25 (openjdk-25-jdk-headless)"
    else
        log "Java $major detected"
    fi
}

install_ghidra() {
    local zip="${GHIDRA_ZIP:-$tools_dir/ghidra.zip}"
    local dest="${GHIDRA_INSTALL_DIR:-$tools_dir/ghidra_install}"
    local url_file="$tools_dir/gh_url.txt"

    if find "$dest" -maxdepth 3 -name analyzeHeadless -type f 2>/dev/null | grep -q .; then
        log "Ghidra already installed at $dest"
        return 0
    fi

    mkdir -p "$tools_dir" "$(dirname "$zip")"

    if [ ! -s "$zip" ]; then
        local url=""
        [ -f "$url_file" ] && url="$(head -1 "$url_file" | tr -d '[:space:]')"
        if [ -z "$url" ]; then
            log "querying the latest Ghidra release..."
            url="$(curl -fsSL -A 'Mozilla/5.0' \
                https://api.github.com/repos/NationalSecurityAgency/ghidra/releases/latest \
                | /opt/venv/bin/python -c 'import json,sys; r=json.load(sys.stdin); print(next(a["browser_download_url"] for a in r["assets"] if a["name"].endswith(".zip") and "PUBLIC" in a["name"]))')"
        fi
        log "downloading $url"
        curl -fL --retry 3 -A 'Mozilla/5.0' -o "$zip.part" "$url"
        mv "$zip.part" "$zip"
    fi

    log "verifying $zip"
    unzip -t -qq "$zip" >/dev/null

    log "extracting to $dest"
    rm -rf "$dest"
    mkdir -p "$dest"
    # unzip (not Python zipfile) preserves the POSIX execute bits.
    unzip -q "$zip" -d "$dest"

    if ! find "$dest" -maxdepth 3 -name analyzeHeadless -type f -exec test -x {} \; -print 2>/dev/null | grep -q .; then
        log "error: analyzeHeadless is missing or not executable under $dest" >&2
        exit 1
    fi
    log "Ghidra ready: $dest"
}

install_qemu() {
    local src="${QEMU_SRC:-$tools_dir/qemu-8.2.2}"
    local build="${QEMU_BUILD:-$tools_dir/qemu-build}"
    local tarball="$tools_dir/qemu-8.2.2.tar.xz"

    if [ -x "$build/qemu-system-arm" ]; then
        log "QEMU already built at $build/qemu-system-arm"
        return 0
    fi

    if [ ! -f "$src/configure" ]; then
        mkdir -p "$tools_dir"
        if [ ! -s "$tarball" ]; then
            log "downloading QEMU 8.2.2 source"
            curl -fL --retry 3 -o "$tarball.part" https://download.qemu.org/qemu-8.2.2.tar.xz
            mv "$tarball.part" "$tarball"
        fi
        log "extracting QEMU source to $tools_dir"
        tar -xJf "$tarball" -C "$tools_dir"
    fi

    log "building qemu-system-arm (this can take 10-20 minutes)"
    bash "$repo_root/qemu/build_qemu.sh" "$src" "$build"
    log "QEMU ready: $build/qemu-system-arm"
}

check_java
if [ "$do_ghidra" = 1 ]; then
    install_ghidra
fi
if [ "$do_qemu" = 1 ]; then
    install_qemu
fi
log "done"
