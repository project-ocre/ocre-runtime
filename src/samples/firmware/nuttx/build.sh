#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build the firmware sample for NuttX. Check docs/building/samples/firmware.md.
#
# Usage: build.sh [OPTION...] BOARD [BUILD_DIR]
#
# BOARD is the name of a file in the boards directory. With -c, it can be any other board of NuttX.
#
#   -i IMAGE  Put an image in the firmware: the name of an example of ocre-sdk, such as hello-world, or the path of a
#             .tar file, which ocre-image makes
#   -c FILE   Add options of NuttX. If one is there more than once, the last one is used
#   -t FILE   Trust the certificates in a file, for downloads with https. Without this, a board trusts none, and the
#             simulator and QEMU trust the ones of ../certificates.conf that this computer has
#   -a DIR    Add the applications of a directory, which is like the one of the NuttX applications
#
# The options can be used several times. The result is in the directory "firmware" of BUILD_DIR.
#
# The first time, it downloads NuttX. After that, only what changed is built again.

set -e

# They have to match, because they are developed together
NUTTX_COMMIT=f9ce00c3ef591ce397af4d27e1663da659c3ebb3
NUTTX_APPS_COMMIT=60f23844dd763f4d5507932cc2f21899a03d0789

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
JOBS="${JOBS:-$(nproc)}"
IMAGE_TOOL="${OCRE_IMAGE_TOOL:-$ROOT/ocre-sdk/tools/ocre-image}"

usage() {
    echo "Usage: $0 [-i IMAGE]... [-c FILE]... [-t FILE]... [-a DIR]... BOARD [BUILD_DIR]"
    echo "These boards are supported:"
    echo "  esp32s3-devkit pimoroni-pico-plus-2-w qemu-armv7a sim"
    exit 2
}

# The options are read again below, when the build directory is there

HAS_CONFIG=
while getopts "i:c:t:a:" OPTION; do
    case "$OPTION" in
        c) HAS_CONFIG=1 ;;
        a)
            if [ ! -d "$OPTARG" ]; then
                echo "$OPTARG is not a directory"
                exit 2
            fi
            ;;
        i | t) ;;
        *) usage ;;
    esac
done

FIRST=$((OPTIND - 1))
case $(($# - FIRST)) in
    1 | 2) ;;
    *) usage ;;
esac
BOARD="$(shift "$FIRST" && echo "$1")"
BUILD_DIR="$(shift "$FIRST" && echo "${2:-build}")"
[ -f "$HERE/boards/$BOARD.conf" ] || [ -n "$HAS_CONFIG" ] || usage

# Without the submodules, the application downloads this version

if WAMR="$(git -C "$ROOT" rev-parse -q --verify :wasm-micro-runtime 2>/dev/null)"; then
    if ! grep -q "\"$WAMR\"" "$ROOT/nuttx/ocre/Kconfig"; then
        echo "Set SYSTEM_OCRE_WAMR_VERSION to $WAMR in $ROOT/nuttx/ocre/Kconfig"
        exit 1
    fi
fi

mkdir -p "$BUILD_DIR"
BUILD_DIR="$(cd "$BUILD_DIR" && pwd)"

fetch() {
    if [ "$(git -C "$1" rev-parse HEAD 2>/dev/null)" != "$3" ]; then
        git init -q "$1"
        # Some submodules have a relative address
        git -C "$1" config remote.origin.url "$2"
        git -C "$1" fetch -q --depth 1 "$2" "$3"
        git -C "$1" checkout -q -f FETCH_HEAD
    fi
}

# NuttX writes the objects next to the sources, so use a tree of symbolic links to them

link_tree() {
    mkdir -p "$2"
    cp -rsf "$1/." "$2/"
    # The files that do not exist anymore
    find -L "$2" -type l -exec rm {} +
}

# What only some boards need, such as files that are not in NuttX. They can replace these functions.

add_options() { :; }
prepare_sources() { :; }
finish() { :; }
# shellcheck disable=SC1090
[ ! -f "$HERE/boards/$BOARD.sh" ] || . "$HERE/boards/$BOARD.sh"

# NuttX, with the corrections that are not there yet

fetch "$BUILD_DIR/nuttx" https://github.com/apache/nuttx "$NUTTX_COMMIT"
fetch "$BUILD_DIR/apps" https://github.com/apache/nuttx-apps "$NUTTX_APPS_COMMIT"

for REPOSITORY in nuttx apps; do
    git -C "$BUILD_DIR/$REPOSITORY" rev-parse HEAD > "$BUILD_DIR/patched.new"
    cat "$ROOT/nuttx/patches/$REPOSITORY"-*.patch >> "$BUILD_DIR/patched.new"
    if ! cmp -s "$BUILD_DIR/patched.new" "$BUILD_DIR/$REPOSITORY.patched"; then
        # A patch can also add files. They are in the index, so that this removes them.
        git -C "$BUILD_DIR/$REPOSITORY" reset -q --hard
        git -C "$BUILD_DIR/$REPOSITORY" apply --index "$ROOT/nuttx/patches/$REPOSITORY"-*.patch
        mv "$BUILD_DIR/patched.new" "$BUILD_DIR/$REPOSITORY.patched"
    fi
done

# The applications

OCRE="$BUILD_DIR/apps/system/ocre"
FIRMWARE="$BUILD_DIR/apps/examples/ocre_firmware"

link_tree "$ROOT/nuttx/ocre" "$OCRE"
link_tree "$HERE/app" "$FIRMWARE"
mkdir -p "$OCRE/ocre"
if [ ! -e "$OCRE/ocre/.git" ]; then
    # The application only downloads the sources without this. It is also for the commit in "ocre version". In the source
    # archive, any file will do. Not a directory, because the build can be inside it.
    ln -s "$(git -C "$ROOT" rev-parse --absolute-git-dir 2>/dev/null || echo "$HERE/build.sh")" "$OCRE/ocre/.git"
fi
for DIR in src tests wasm-micro-runtime; do
    link_tree "$ROOT/$DIR" "$OCRE/ocre/$DIR"
done

# The options

CONFIG="$BUILD_DIR/extra.conf"
USER_CONFIG="$BUILD_DIR/user.conf"
IMAGES="$BUILD_DIR/images.c"

# The files of this sample
PARTS="prj.conf webclient.conf ssh.conf"
if [ -f "$HERE/boards/$BOARD.conf" ]; then
    # The remote control needs the same from the hardware
    ! grep -q "^CONFIG_OCRE_DOWNLOAD_HTTPS=y" "$HERE/boards/$BOARD.conf" || PARTS="$PARTS https.conf remote.conf"
    PARTS="$PARTS boards/$BOARD.conf"
fi
: > "$USER_CONFIG"

COUNT=0
NAMES=
CERTIFICATES=
echo '#include "preload.h"' > "$IMAGES"
: > "$BUILD_DIR/added.kconfig"

OPTIND=1
while getopts "i:c:t:a:" OPTION; do
    case "$OPTION" in
        i)
            FILE="$OPTARG"
            case "$FILE" in
                *.wasm)
                    NAME="$(basename "$FILE" .wasm)"
                    echo "'$FILE' is not an image. For an example of ocre-sdk, use only its name: $NAME. For a file," \
                        "make an image and use that: $IMAGE_TOOL build -t $NAME -o $NAME.tar $FILE"
                    exit 1
                    ;;
            esac
            if [ ! -f "$FILE" ]; then
                FILE="$BUILD_DIR/images/$OPTARG.tar"
                if [ ! -f "$BUILD_DIR/images/configured" ]; then
                    cmake -S "$ROOT/ocre-sdk" -B "$BUILD_DIR/images" -DWAMR_ROOT="$ROOT/wasm-micro-runtime" \
                        > "$BUILD_DIR/images.log"
                    touch "$BUILD_DIR/images/configured"
                fi
                cmake --build "$BUILD_DIR/images" --target "$OPTARG" -- -j "$JOBS" >> "$BUILD_DIR/images.log"
                "$IMAGE_TOOL" build -t "$OPTARG" -o "$FILE" "$BUILD_DIR/images/dist/$OPTARG.wasm"
            fi
            # This also finds out if the file is valid, and which name the image has
            rm -rf "$BUILD_DIR/stored"
            "$IMAGE_TOOL" store "$BUILD_DIR/stored" "$FILE"
            NAME="$(sed -n '1s/=.*//p' "$BUILD_DIR/stored/names")"
            rm -rf "$BUILD_DIR/stored"
            {
                echo "static const unsigned char image${COUNT}[] = {"
                xxd -i < "$FILE"
                echo "};"
            } >> "$IMAGES"
            NAMES="$NAMES	{\"$NAME\", image$COUNT, sizeof(image$COUNT)},
"
            COUNT=$((COUNT + 1))
            ;;
        # The last line can be without an end, and the next file must not continue it
        c) { cat "$OPTARG" && echo; } >> "$USER_CONFIG" ;;
        t) CERTIFICATES="$CERTIFICATES $(cd "$(dirname "$OPTARG")" && pwd)/$(basename "$OPTARG")" ;;
        a)
            # Without a match, the pattern itself is the name. A new category also has files, such as its
            # Make.defs. The ones of NuttX stay.
            for ENTRY in "$OPTARG"/*/*; do
                TARGET="$BUILD_DIR/apps/${ENTRY#"$OPTARG"/}"
                if [ -d "$ENTRY" ]; then
                    link_tree "$(cd "$ENTRY" && pwd)" "$TARGET"
                    find -L "$ENTRY" -name Kconfig -exec cat {} + >> "$BUILD_DIR/added.kconfig"
                elif [ -f "$ENTRY" ] && { [ ! -e "$TARGET" ] || [ -L "$TARGET" ]; }; then
                    mkdir -p "$(dirname "$TARGET")"
                    ln -sf "$(cd "$(dirname "$ENTRY")" && pwd)/$(basename "$ENTRY")" "$TARGET"
                fi
            done
            ;;
        *) ;;
    esac
done

printf 'const struct ocre_firmware_image ocre_firmware_images[] = {\n%s\t{0}};\n' "$NAMES" >> "$IMAGES"
cmp -s "$IMAGES" "$FIRMWARE/images.c" || cp "$IMAGES" "$FIRMWARE/images.c"

# The last value of an option counts, so the ones of the user are at the end. A comment can also have the name of an option.

write_config() {
    (cd "$HERE" && for PART in $PARTS; do cat "$PART"; done) > "$CONFIG"
    cat "$USER_CONFIG" >> "$CONFIG"
}

last_value() {
    grep -E "^($1=.*|# $1 is not set)\$" "$CONFIG" | tail -n 1
}

is_enabled() {
    [ "$(last_value "$1")" = "$1=y" ]
}

is_disabled() {
    [ "$(last_value "$1")" = "# $1 is not set" ]
}

# If somebody has disabled the downloads, https, the remote control or SSH with -c, the options that it needs are not
# there. So do not use our file with them. What the user has written always stays.

leave_out() {
    PARTS="$(echo " $PARTS " | sed "s| $1 | |")"
    write_config
}

leave_out_unless() {
    FILE="$1"
    shift
    for OPTION in "$@"; do
        ! is_enabled "$OPTION" || return 0
    done

    leave_out "$FILE"
}

write_config
leave_out_unless webclient.conf CONFIG_NETUTILS_WEBCLIENT
# It is a part of ocred, which needs the downloads
if is_disabled CONFIG_SYSTEM_OCRE_DAEMON || is_disabled CONFIG_NETUTILS_WEBCLIENT; then
    leave_out remote.conf
else
    leave_out_unless remote.conf CONFIG_OCRE_REMOTE
fi
# The signatures of the images and the remote control also need Mbed TLS
leave_out_unless https.conf CONFIG_OCRE_DOWNLOAD_HTTPS CONFIG_OCRE_ONLY_SIGNED_IMAGES CONFIG_OCRE_SIGNATURE_P384 \
    CONFIG_OCRE_SIGNATURE_P521 CONFIG_OCRE_REMOTE
leave_out_unless ssh.conf CONFIG_NETUTILS_DROPBEAR

# In a simulator, https should work without more options. Its memory is large enough for all the authorities of a release.
# For a board, the user chooses them.

TRUSTED=
if [ -z "$CERTIFICATES" ] && is_enabled CONFIG_OCRE_DOWNLOAD_HTTPS && ! grep -q "^CONFIG_OCRE_HTTPS_CA_FILES=" "$CONFIG"; then
    case "$BOARD" in
        sim | qemu-*)
            FOUND=0
            MISSING=0
            for FILE in $(grep '^/' "$HERE/../certificates.conf"); do
                if [ -f "$FILE" ]; then
                    CERTIFICATES="$CERTIFICATES $FILE"
                    FOUND=$((FOUND + 1))
                else
                    MISSING=$((MISSING + 1))
                fi
            done
            TRUSTED="It trusts $FOUND certificate authorities for https, from src/samples/firmware/certificates.conf"
            [ "$MISSING" -eq 0 ] || TRUSTED="$TRUSTED. This computer does not have the files of $MISSING others"
            ;;
    esac
fi

[ -z "$CERTIFICATES" ] || echo "CONFIG_OCRE_HTTPS_CA_FILES=\"${CERTIFICATES# }\"" >> "$CONFIG"

add_options

# Configuration. If neither it nor the options that exist have changed, do not touch it, because NuttX would build
# everything again.

cd "$BUILD_DIR"
{
    cat extra.conf apps/system/ocre/Kconfig apps/examples/ocre_firmware/Kconfig added.kconfig
    # The version of NuttX and the patches. They can have new options too.
    cat nuttx.patched apps.patched
} > configured.new

if [ ! -f nuttx/.config ] || ! cmp -s configured.new configured; then
    rm -f configured
    [ ! -f nuttx/.config ] || make -C nuttx distclean > configure.log

    # Only the last value of each option
    awk '/^CONFIG_|^# CONFIG_[A-Za-z0-9_]* is not set$/ { match($0, /CONFIG_[A-Za-z0-9_]*/)
        value[substr($0, RSTART, RLENGTH)] = $0 } END { for (name in value) print value[name] }' extra.conf > expected.conf

    # A board has several configurations in NuttX. A line of its file tells which one is the base. The last one counts,
    # as for the options.
    BASE="$(sed -n 's/^# NuttX configuration: //p' extra.conf | tail -n 1)"
    (cd nuttx && ./tools/configure.sh -l "$BOARD:${BASE:-nsh}" && cat ../expected.conf >> .config &&
        make olddefconfig) >> configure.log 2>&1 || { cat configure.log; exit 1; }

    # If an option is disabled, the ones that belong to it do not exist. The beginning of their name is the same, as for
    # CONFIG_OCRE_VFS and CONFIG_OCRE_VFS_MMIO. This is only for our files: an option of the user always has to be there.
    belongs_to_disabled() {
        ! grep -qxF "$2" user.conf || return 1
        PARENT="$1"
        while [ "${PARENT%_*}" != "$PARENT" ]; do
            PARENT="${PARENT%_*}"
            ! grep -qxF "# $PARENT is not set" expected.conf || return 0
        done
        return 1
    }

    while IFS= read -r LINE; do
        NAME="$(echo "$LINE" | grep -o 'CONFIG_[A-Za-z0-9_]*')"
        if ! grep -qxF "$LINE" nuttx/.config && { [ "${LINE#\#}" = "$LINE" ] || grep -q "^$NAME=" nuttx/.config; } &&
            ! belongs_to_disabled "$NAME" "$LINE"; then
            echo "NuttX did not accept: $LINE"
            exit 1
        fi
    done < expected.conf
    mv configured.new configured
fi

prepare_sources
make -C nuttx -j "$JOBS" V=0

# The files of the board are in the same flash, after the firmware. NuttX does not notice if the firmware is larger, and
# then each of them destroys the other one.

LIMIT="$(sed -n 's/^CONFIG_[A-Z0-9]*_[A-Z]*_MTD_OFFSET=//p' nuttx/.config)"
SIZE="$([ -z "$LIMIT" ] || wc -c < nuttx/nuttx.bin | tr -d ' ')"
if [ -n "$LIMIT" ] && [ "$SIZE" -gt "$((LIMIT))" ]; then
    echo "The firmware has $SIZE bytes, but the files of the board begin at $((LIMIT)) in the flash. Use fewer or" \
        "smaller images with -i, and load the others later"
    exit 1
fi

rm -rf firmware
mkdir firmware
cp nuttx/nuttx nuttx/.config firmware/
finish
echo "The firmware is in $BUILD_DIR/firmware"
[ -z "$TRUSTED" ] || echo "$TRUSTED"
