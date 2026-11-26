# S5 reverse-engineering dev container

A privileged Ubuntu 24.04 container with the OpenCode agent harness, the S5
service-USB client, ARM payload toolchain, and the firmware-analysis tools.

## What is inside

- `opencode` 2.4.0 (same major/version as the host, installed from npm)
- Python `/opt/venv`: pyusb, capstone, pycryptodome, numpy, pillow, zstandard, lz4,
  pyelftools, unicorn 2.1.4
- QEMU 8.2.2 build deps: ninja, meson, glib, pixman, zlib, libfdt, libslirp, flex/bison
- `arm-none-eabi-gcc` for Thumb payloads, `gdb-multiarch`, binutils/newlib
- `squashfs-tools`, `libusb`, `usbutils`, git, zsh, tmux, ripgrep, fzf, jq,
  OpenJDK 21 (for Ghidra headless)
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
is missing in the image at the host version.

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
