FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive
ARG OPENCODE_VERSION=2.4.0
ENV TZ=Asia/Shanghai \
    LANG=C.UTF-8 \
    PATH=/opt/venv/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin

# System + S5 reverse-engineering toolchain.
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      ca-certificates \
      curl \
      gnupg \
      git \
      sudo \
      zsh \
      tmux \
      less \
      file \
      xxd \
      jq \
      ripgrep \
      fzf \
      htop \
      vim \
      nano \
      strace \
      ltrace \
      patchelf \
      elfutils \
      tree \
      shellcheck \
      gawk \
      pv \
      gh \
      build-essential \
      pkg-config \
      cmake \
      autoconf \
      automake \
      libtool \
      gettext \
      texinfo \
      bc \
      cpio \
      rsync \
      python3 \
      python3-venv \
      python3-dev \
      libusb-1.0-0 \
      libusb-1.0-0-dev \
      usbutils \
      gcc-arm-none-eabi \
      binutils-arm-none-eabi \
      libnewlib-arm-none-eabi \
      gdb-multiarch \
      squashfs-tools \
      device-tree-compiler \
      u-boot-tools \
      mtd-utils \
      android-sdk-libsparse-utils \
      binwalk \
      p7zip-full \
      zstd \
      lz4 \
      bsdextrautils \
      unzip \
      wget \
      xz-utils \
      flex \
      bison \
      ninja-build \
      meson \
      libglib2.0-dev \
      libpixman-1-dev \
      zlib1g-dev \
      libfdt-dev \
      libslirp-dev \
      libncurses-dev \
      libssl-dev \
      imagemagick \
      ffmpeg \
      sox \
      socat \
      netcat-openbsd \
      openocd \
      minicom \
      qemu-utils \
      openjdk-25-jdk-headless \
 && rm -rf /var/lib/apt/lists/*

# Ghidra 12.2 requires JDK 25; Ubuntu 24.04 provides openjdk-25 in updates.
ENV JAVA_HOME=/usr/lib/jvm/java-25-openjdk-amd64

# Node 24 LTS + the OpenCode agent harness.
RUN curl -fsSL https://deb.nodesource.com/setup_24.x | bash - \
 && apt-get install -y --no-install-recommends nodejs \
 && npm install -g --allow-scripts=@opencode/cli "@opencode/cli@${OPENCODE_VERSION}" \
 && npm cache clean --force \
 && rm -rf /var/lib/apt/lists/*

# Python environment used by the S5 service-USB and analysis tools.
RUN python3 -m venv /opt/venv \
 && /opt/venv/bin/pip install --no-cache-dir --upgrade pip \
 && /opt/venv/bin/pip install --no-cache-dir \
      pyusb \
      capstone \
      pycryptodome \
      numpy \
      pillow \
      zstandard \
      lz4 \
      pyelftools \
      unicorn==2.1.4 \
      pyyaml \
      requests \
      vmlinux-to-elf

# Non-root user with the same UID/GID as the typical host user. This keeps
# bind-mounted workspace and OpenCode config files writable without root.
RUN if id -u ubuntu >/dev/null 2>&1; then \
      usermod -s /bin/zsh ubuntu; \
    else \
      useradd -m -u 1000 -s /bin/zsh ubuntu; \
    fi \
 && echo 'ubuntu ALL=(ALL) NOPASSWD:ALL' > /etc/sudoers.d/ubuntu \
 && chmod 0440 /etc/sudoers.d/ubuntu \
 && mkdir -p \
      /home/ubuntu/.config/opencode \
      /home/ubuntu/.local/share/opencode \
      /home/ubuntu/.agents/skills \
 && chown -R ubuntu:ubuntu /home/ubuntu

# Oh My Zsh plus two small, widely used plugins. Installed as `ubuntu` so the
# dotfiles are owned by the unprivileged runtime user.
RUN su - ubuntu -c 'git clone --depth=1 https://github.com/ohmyzsh/ohmyzsh.git "$HOME/.oh-my-zsh"' \
 && su - ubuntu -c 'cp "$HOME/.oh-my-zsh/templates/zshrc.zsh-template" "$HOME/.zshrc"' \
 && su - ubuntu -c 'git clone --depth=1 https://github.com/zsh-users/zsh-autosuggestions "$HOME/.oh-my-zsh/custom/plugins/zsh-autosuggestions"' \
 && su - ubuntu -c 'git clone --depth=1 https://github.com/zsh-users/zsh-syntax-highlighting.git "$HOME/.oh-my-zsh/custom/plugins/zsh-syntax-highlighting"' \
 && sed -i 's/^plugins=(git)$/plugins=(git zsh-autosuggestions zsh-syntax-highlighting)/' /home/ubuntu/.zshrc \
 && sed -i 's|^source \$ZSH/oh-my-zsh.sh$|# Container defaults\nDISABLE_AUTO_UPDATE="true"\nzstyle ":omz:update" mode disabled\nsetopt SHARE_HISTORY\n\n&|' /home/ubuntu/.zshrc \
 && chown -R ubuntu:ubuntu /home/ubuntu/.oh-my-zsh /home/ubuntu/.zshrc

# Entrypoint starts the managed OpenCode background server, then runs the
# compose keep-alive command.
COPY scripts/devcontainer-entrypoint.sh /usr/local/bin/devcontainer-entrypoint.sh
COPY scripts/start-opencode-server.sh /usr/local/bin/start-opencode-server.sh
COPY scripts/opencode-bg.sh /usr/local/bin/opencode-bg
RUN chmod 0755 \
      /usr/local/bin/devcontainer-entrypoint.sh \
      /usr/local/bin/start-opencode-server.sh \
      /usr/local/bin/opencode-bg

USER ubuntu
ENV HOME=/home/ubuntu
WORKDIR /work
ENTRYPOINT ["/usr/local/bin/devcontainer-entrypoint.sh"]
CMD ["sleep", "infinity"]
