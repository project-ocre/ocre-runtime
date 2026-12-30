# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The QEMU of Ubuntu 24.04 is too old: see docs/building/boards/nuttx/qemu.md. So build only what the tests use.

FROM ubuntu:24.04 AS qemu

ARG QEMU_VERSION=11.1.4
ARG QEMU_SHA256=2ec793f6eb71425797906837e05f7539df2ba580810d5bcfcbb06f2dc9b07458

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    ca-certificates \
    curl \
    libfdt-dev \
    libglib2.0-dev \
    libslirp-dev \
    ninja-build \
    pkg-config \
    python3-venv \
    xz-utils

RUN mkdir -p /tmp/qemu/build && cd /tmp/qemu && \
    curl -sSfL -o /tmp/qemu.tar.xz https://download.qemu.org/qemu-$QEMU_VERSION.tar.xz && \
    echo "$QEMU_SHA256  /tmp/qemu.tar.xz" | sha256sum -c && \
    tar xJf /tmp/qemu.tar.xz --strip-components=1 && \
    cd build && \
    ../configure --prefix=/opt/qemu --target-list=arm-softmmu --without-default-features --disable-install-blobs \
        --enable-tcg --enable-fdt=system --enable-slirp && \
    ninja && \
    ninja install && \
    strip /opt/qemu/bin/qemu-system-arm

FROM ubuntu:24.04 AS ocre-ci

ARG USERNAME=ocre-dev
ARG USER_UID=1000
ARG USER_GID=$USER_UID

ARG WASI_SDK_VERSION=29
ARG ESP_GCC_VERSION=14.2.0_20241119
ARG ESPTOOL_VERSION=5.3.1
ARG GCOVR_VERSION=8.9

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    bison \
    build-essential \
    ca-certificates \
    cmake \
    curl \
    flex \
    gcc-arm-none-eabi \
    git \
    gperf \
    jq \
    kconfig-frontends-nox \
    libcurl4-openssl-dev \
    libelf-dev \
    libfdt1 \
    libglib2.0-0t64 \
    libnewlib-arm-none-eabi \
    libslirp0 \
    libssl-dev \
    openssh-client \
    openssl \
    python3 \
    python3-venv \
    sudo \
    unzip \
    xz-utils \
    xxd \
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
        echo "WASI-SDK not available for $(uname -m), skipping: the images of the containers cannot be built here"; \
    fi

# The compiler for the ESP32-S3. It is also for other chips, and has a second C library and the library of C++. Without
# them, it has 190 MB instead of 1.1 GB.
RUN ARCH=$(uname -m); \
    if [ "$ARCH" = "x86_64" ] || [ "$ARCH" = "aarch64" ]; then \
        mkdir /opt/xtensa-esp-elf && \
        curl -sSL https://github.com/espressif/crosstool-NG/releases/download/esp-$ESP_GCC_VERSION/xtensa-esp-elf-$ESP_GCC_VERSION-$ARCH-linux-gnu.tar.xz | \
            tar xJf - --strip-components=1 -C /opt/xtensa-esp-elf \
                --exclude="*/picolibc" --exclude="*/esp32" --exclude="*/esp32s2" --exclude="*/no-rtti" --exclude="*/c++" \
                --exclude="*stdc++*" --exclude="*/plugin" --exclude="*-lto-dump" --exclude="*/share"; \
    else \
        echo "The compiler for the ESP32-S3 is not available for $(uname -m), skipping"; \
    fi

ENV PATH="${PATH}:/opt/xtensa-esp-elf/bin"

# NuttX uses it to create the file for the flash of the ESP32-S3
RUN python3 -m venv /opt/esptool && \
    /opt/esptool/bin/pip install --no-cache-dir "esptool==$ESPTOOL_VERSION" && \
    ln -s /opt/esptool/bin/esptool /opt/esptool/bin/esptool.py /usr/local/bin/

# For the coverage of the tests in the simulator
RUN python3 -m venv /opt/gcovr && \
    /opt/gcovr/bin/pip install --no-cache-dir "gcovr==$GCOVR_VERSION" && \
    ln -s /opt/gcovr/bin/gcovr /usr/local/bin/

COPY --from=qemu /opt/qemu/bin/qemu-system-arm /usr/local/bin/

FROM ocre-ci AS ocre-dev

# Accomodate the user for devcontainer
RUN (userdel -r $USERNAME ; userdel -r `id -nu $USER_UID` ; groupdel `id -ng $USER_GID`) || true \
    && groupadd --gid $USER_GID $USERNAME \
    && useradd --uid $USER_UID --gid $USER_GID -m $USERNAME -s /bin/bash \
    && echo $USERNAME ALL=\(root\) NOPASSWD:ALL > /etc/sudoers.d/$USERNAME \
    && chmod 0440 /etc/sudoers.d/$USERNAME

USER $USERNAME

WORKDIR /home/$USERNAME
