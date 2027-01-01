# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

FROM ubuntu:24.04 AS ocre-ci

ARG USERNAME=ocre-dev
ARG USER_UID=1000
ARG USER_GID=$USER_UID

ARG NODE_MAJOR=20
ARG WASI_SDK_VERSION=29
ARG GCOVR_VERSION=8.9

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    curl \
    gcc \
    git \
    gpg \
    make \
    build-essential \
    cmake \
    cppcheck \
    clang \
    clang-format \
    clang-tidy \
    clang-tools \
    libclang-rt-dev \
    libcurl4-openssl-dev \
    libssl-dev \
    llvm \
    net-tools \
    sudo \
    jq \
    yamllint \
    python3-autopep8 \
    python3-venv \
    markdownlint \
    && curl -fsSL https://deb.nodesource.com/gpgkey/nodesource-repo.gpg.key | gpg --dearmor -o /etc/apt/keyrings/nodesource.gpg && \
    echo "deb [signed-by=/etc/apt/keyrings/nodesource.gpg] https://deb.nodesource.com/node_$NODE_MAJOR.x nodistro main" | tee /etc/apt/sources.list.d/nodesource.list && \
    apt-get update && apt-get install -y --no-install-recommends \
    nodejs \
    && apt-get clean -y\
    && update-alternatives --install /usr/bin/python python /usr/bin/python3 50

# For the unit tests with 32 bits, which only an x86-64 computer runs without an emulator. The package libcurl4-openssl-dev
# cannot be there for both at the same time, but its headers are the same. So this only adds the library.
RUN if [ "$(dpkg --print-architecture)" = amd64 ]; then \
        dpkg --add-architecture i386 && \
        apt-get update && apt-get install -y --no-install-recommends gcc-multilib libssl-dev:i386 libcurl4t64:i386 && \
        apt-get clean -y && \
        ln -s ../x86_64-linux-gnu/curl /usr/include/i386-linux-gnu/curl && \
        ln -s libcurl.so.4 /usr/lib/i386-linux-gnu/libcurl.so; \
    fi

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

# For the coverage of the tests
RUN python3 -m venv /opt/gcovr && \
    /opt/gcovr/bin/pip install --no-cache-dir "gcovr==$GCOVR_VERSION" && \
    ln -s /opt/gcovr/bin/gcovr /usr/local/bin/

FROM ocre-ci AS ocre-dev

# Accomodate the user for devcontainer
RUN (userdel -r $USERNAME ; userdel -r `id -nu $USER_UID` ; groupdel `id -ng $USER_GID`) || true \
    && groupadd --gid $USER_GID $USERNAME \
    && useradd --uid $USER_UID --gid $USER_GID -m $USERNAME -s /bin/bash \
    && echo $USERNAME ALL=\(root\) NOPASSWD:ALL > /etc/sudoers.d/$USERNAME \
    && chmod 0440 /etc/sudoers.d/$USERNAME

USER $USERNAME

WORKDIR /home/$USERNAME
