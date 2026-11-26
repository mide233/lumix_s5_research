# S5 reverse-engineering dev container

A privileged Ubuntu 24.04 container with the OpenCode agent harness, the S5
service-USB client, ARM payload toolchain, and the firmware-analysis tools.

## What is inside

- `opencode` 2.4.0 (same major/version as the host, installed from npm)
- Python `/opt/venv`: pyusb, capstone, pycryptodome, numpy, pillow, zstandard, lz4,
  pyelftools, unicorn 2.1.4, pyyaml, requests, vmlinux-to-elf
- QEMU 8.2.2 build deps: ninja, meson, glib, pixman, zlib, libfdt, libslirp, flex/bison
- `arm-none-eabi-gcc` for Thumb payloads, `gdb-multiarch`, binutils/newlib
- Firmware tooling: `squashfs-tools`, `binwalk`, `p7zip-full`, `dtc`,
  `mkimage` (u-boot-tools), `mtd-utils`, `simg2img`, `zstd`, `lz4`, `hexdump`
- Media/audio: ImageMagick (`convert`), `ffmpeg`, `sox`
- Debug/serial: `openocd`, `minicom`, `socat`, `netcat`
- `libusb`, `usbutils`, git, zsh, tmux, ripgrep, fzf, jq, `cmake`, autotools
- OpenJDK 25 (required by Ghidra 12.2 headless)
- Oh My Zsh for user `ubuntu` (with `zsh-autosuggestions` and
  `zsh-syntax-highlighting`)
- user `ubuntu` (UID/GID 1000) with passwordless sudo
- workspace mounted at `/work`

## Build and start

```bash
bash .devcontainer/run.sh
```

Or use VS Code's "Reopen in Container". The devcontainer runs two host-side
scripts before starting:

- `generate-local-override.sh` creates `.devcontainer/.generated/docker-compose.local.override.yml`
  with the host OpenCode config/data and skill mounts.
- `probe-host-tools.sh` records the host `opencode`/`codex`/`claude`/`lark-cli`
  versions in `.devcontainer/.generated/host-tools.manifest`.

`postCreateCommand` symlinks shell history and installs any host agent CLI that
is missing in the image at the host version. Host entries marked `absent` or
with an unparseable version are skipped silently. OpenCode is kept at the
version pinned in the image; set `BOOTSTRAP_OPENCODE_UPGRADE=1` to try to match
the host version if the npm postinstall can reach the network.

## Oh My Zsh

The image installs Oh My Zsh for `ubuntu` and makes zsh the login shell. Existing
containers created before this change can be updated in place:

```bash
git clone --depth=1 https://github.com/ohmyzsh/ohmyzsh.git ~/.oh-my-zsh
cp ~/.oh-my-zsh/templates/zshrc.zsh-template ~/.zshrc
# then add zsh-autosuggestions / zsh-syntax-highlighting to plugins=()
```

## Restoring the heavy reverse-engineering tools

Ghidra 12.2 and the patched QEMU build are intentionally not baked into the
image. They live under `tools_re/` on the bind-mounted workspace, so they
survive container rebuilds and only need to be restored after moving to a new
workspace checkout:

```bash
bash .devcontainer/scripts/provision-re-tools.sh          # Ghidra + QEMU
bash .devcontainer/scripts/provision-re-tools.sh --ghidra # Ghidra only
bash .devcontainer/scripts/provision-re-tools.sh --qemu   # QEMU only
```

The script is idempotent. It downloads Ghidra 12.2 PUBLIC into
`tools_re/ghidra_install/`, downloads/extracts QEMU 8.2.2 into
`tools_re/qemu-8.2.2/` when missing, and builds
`tools_re/qemu-build/qemu-system-arm`. Ghidra 12.2 requires the JDK 25 installed
by the image; `ghidra_farm.sh` and `reinstall_ghidra.sh` pick it up through
`JAVA_HOME`/the system `java`.

## OpenCode background server

The container entrypoint starts the official managed background server with
`opencode service start`. It listens on a non-standard port so it does not
collide with the desktop OpenCode app or common dev ports:

- URL: `http://127.0.0.1:4001/`
- password: `opencode service get password`
- status: `opencode service status`
- restart: `opencode service restart`
- stop: `opencode service stop`

Because the compose service uses `network_mode: host`, `127.0.0.1:4001` inside
the container *is* the host's loopback address. Point a browser or the OpenCode
desktop client at `http://127.0.0.1:4001/` and enter the password.

Override the defaults through the environment (for example in your shell before
`run.sh` or in a local `.env`):

```bash
OPENCODE_SERVER_PORT=4001       # any free non-standard port
OPENCODE_SERVER_HOST=127.0.0.1  # use 0.0.0.0 to expose it on the LAN
OPENCODE_SERVER_ENABLED=0       # disable the background server
```

The server settings are persisted in the shared OpenCode config
(`~/.config/opencode/service.json`); the script only writes `port`/`hostname`
when they differ. Server logs live in
`~/.local/share/opencode/log/opencode.log`.

The helper is idempotent, so it is also run from `postStartCommand`:

```bash
bash .devcontainer/scripts/start-opencode-server.sh
```

### Launching the TUI against the background server

Use the installed `opencode-bg` wrapper (also available as
`.devcontainer/scripts/opencode-bg.sh`) instead of starting a private server
per shell:

```bash
opencode-bg                 # interactive TUI on the shared server
opencode-bg --continue      # normal opencode flags are forwarded
opencode-bg models          # non-interactive subcommands work too
```

It ensures the background server is running, reads its URL and password, and
then executes `opencode --server <url>` with `OPENCODE_PASSWORD` /
`OPENCODE_SERVER_PASSWORD` set. Running plain `opencode` without
`--standalone` also uses the managed service, but the wrapper makes the target
explicit.

## Keeping the container running after VS Code exits

`devcontainer.json` sets `"shutdownAction": "none"`, so closing the VS Code
window (or losing the remote connection) leaves the compose service running.
`docker-compose.yml` also sets `restart: unless-stopped`, so the container comes
back after a Docker/host restart as long as it was not stopped manually.

The container itself runs a `while sleep 1000` keep-alive command, and
`run.sh` starts it detached with `docker compose up -d`. To stop it explicitly:

```bash
docker compose -f .devcontainer/docker-compose.yml \
  -f .devcontainer/.generated/docker-compose.local.override.yml stop
```

## USB

The compose service runs `privileged` with host networking and mounts `/dev`, so
the camera's `04da:2370` service interface is visible directly. Use a USB 2.0
port/cable: the S5 service firmware resets on SuperSpeed bulk transfers.

```bash
lsusb -d 04da:2370
/opt/venv/bin/python tools/s5_status.py
```

## Generated files

`.devcontainer/.generated/` and `.devcontainer/.zsh_history` are ignored. The
override is regenerated from the host environment on every start, so paths do
not leak into the repository.
