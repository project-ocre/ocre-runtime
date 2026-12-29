# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

FROM ubuntu:24.04 AS base

ARG USERNAME=ocre-dev
ARG USER_UID=1000
ARG USER_GID=$USER_UID

ARG NODE_MAJOR=20
ARG WASI_SDK_VERSION=29

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    ca-certificates \
    ccache \
    clang \
    clang-format \
    clang-tools \
    cmake \
    cppcheck \
    curl \
    device-tree-compiler \
    dfu-util \
    file \
    gcc \
    git \
    gperf \
    gpg \
    jq \
    libcurl4-openssl-dev \
    libmagic1 \
    libsdl2-dev \
    libssl-dev \
    llvm \
    make \
    net-tools \
    ninja-build \
    openssh-client \
    python3-dev \
    python3-venv \
    python3-tk \
    sudo \
    wget \
    xz-utils \
    && curl -fsSL https://deb.nodesource.com/gpgkey/nodesource-repo.gpg.key | gpg --dearmor -o /etc/apt/keyrings/nodesource.gpg && \
    echo "deb [signed-by=/etc/apt/keyrings/nodesource.gpg] https://deb.nodesource.com/node_$NODE_MAJOR.x nodistro main" | tee /etc/apt/sources.list.d/nodesource.list && \
    apt-get update && apt-get install -y --no-install-recommends \
    nodejs \
    && apt-get clean -y\
    && update-alternatives --install /usr/bin/python python /usr/bin/python3 50

# The repository is mounted from the computer, and can belong to another user than the one in the container. Then git
# refuses to use it, and the build of Ocre fails. The only repositories here are the ones that the user brings.
RUN git config --system --add safe.directory '*'

# Install wasi-sdk (pre-built binaries available for x86_64 and arm64 only)
RUN ARCH=$(uname -m); \
    if [ "$ARCH" = "aarch64" ]; then ARCH=arm64; fi; \
    if [ "$ARCH" = "x86_64" ] || [ "$ARCH" = "arm64" ]; then \
        mkdir /opt/wasi-sdk && \
        curl -sSL https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-$WASI_SDK_VERSION/wasi-sdk-$WASI_SDK_VERSION.0-${ARCH}-linux.tar.gz | \
            tar zxvf - --strip-components=1 -C /opt/wasi-sdk; \
    else \
        mkdir -p /opt/wasi-sdk; \
        echo "WASI-SDK not available for $(uname -m), skipping (it is not possible to build container images)"; \
    fi

# The version of esptool is the one that zephyr/requirements.txt of hal_espressif needs
RUN python -m venv /opt/zephyr-venv && \
    . /opt/zephyr-venv/bin/activate && \
    pip install \
        west \
        littlefs-python \
        "esptool>=5.3.0"

# Install the SDK on a separate stage to avoid layer cluttering

FROM base AS zephyr-sdk

RUN mkdir -p /tmp/zephyrproject/ocre-runtime

COPY west.yml /tmp/zephyrproject/ocre-runtime/west.yml

# GitHub only answers a few requests without a login, and in CI many computers share them. The token is a secret of the
# build, so it is not in the image. Without it, this works too.
RUN --mount=type=secret,id=github_token \
    TOKEN="$(cat /run/secrets/github_token 2>/dev/null || true)" && \
    . /opt/zephyr-venv/bin/activate && \
    cd /tmp/zephyrproject && \
    west init -l ocre-runtime && \
    west update -n zephyr && \
    west packages pip --install && \
    west sdk install ${TOKEN:+--personal-access-token "$TOKEN"} --install-base /opt -t \
        x86_64-zephyr-elf \
        aarch64-zephyr-elf \
        arm-zephyr-eabi \
        riscv64-zephyr-elf \
        xtensa-espressif_esp32s3_zephyr-elf


FROM base AS ocre-ci

COPY --from=zephyr-sdk /opt/. /opt

RUN printf "\n%s\n" '. /opt/zephyr-venv/bin/activate' >> /etc/skel/.bashrc

FROM ocre-ci AS ocre-dev

# Accomodate the user for devcontainer
RUN (userdel -r $USERNAME ; userdel -r `id -nu $USER_UID` ; groupdel `id -ng $USER_GID`) || true \
    && groupadd --gid $USER_GID $USERNAME \
    && useradd --uid $USER_UID --gid $USER_GID -m $USERNAME -s /bin/bash \
    && echo $USERNAME ALL=\(root\) NOPASSWD:ALL > /etc/sudoers.d/$USERNAME \
    && chmod 0440 /etc/sudoers.d/$USERNAME

USER $USERNAME

WORKDIR /home/$USERNAME
