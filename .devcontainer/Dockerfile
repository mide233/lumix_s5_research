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
      build-essential \
      pkg-config \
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
      openjdk-21-jdk-headless \
 && rm -rf /var/lib/apt/lists/*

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
      unicorn==2.1.4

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

USER ubuntu
WORKDIR /work
CMD ["sleep", "infinity"]
