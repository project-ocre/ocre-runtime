#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Make the images of this directory again, for images.c. Needs Docker with buildx, Podman, and the script ocre-image of
# the Ocre SDK. The digests are different each time, because the tools write the time.
#
# Usage: make_images.sh OCRE_IMAGE

set -ex

OCRE_IMAGE="$(realpath "$1")"
DATA="$(realpath "$(dirname "$0")")"
NAME=ghcr.io/user/hello:1.0
DIR="$(mktemp -d)"
cd "$DIR"

# The smallest module, the start of a compiled file, and other files with two kinds of links

mkdir web out
printf '\0asm\1\0\0\0' > hello.wasm
printf '\0aot\6\0\0\0' > hello.aot
echo Hello > web/index.html
ln -s index.html web/start.html
ln web/index.html web/same.html

cat > Containerfile <<EOF
FROM scratch
COPY hello.wasm /
COPY web /web
ENTRYPOINT ["/hello.wasm"]
CMD ["--port", "80"]
ENV MODE=auto
LABEL org.project-ocre.need.server="/dev/server=connection,about=Where to\, or address"
LABEL org.project-ocre.need.led="/dev/led=pin,out,optional"
EOF

ocre_image() {
    python3 "$OCRE_IMAGE" build -t "$NAME" -o "out/$1.tar" --env MODE=auto \
        --need 'server:/dev/server=connection,about=Where to\, or address' --need led:/dev/led=pin,out,optional \
        $2 hello.wasm --port 80
}

ocre_image ocre-image
ocre_image ocre-image-gzip "--compression gzip"
ocre_image ocre-image-platforms "--platform wasip1/wasm --platform wasip1/arm/v8m=hello.aot"
python3 "$OCRE_IMAGE" build -t "$NAME" -o out/ocre-image-artifact.tar --artifact hello.wasm

buildx() {
    docker buildx build --platform wasip1/wasm -f Containerfile --provenance="$2" \
        --output "type=oci,name=$NAME,dest=out/$1.tar,$3" .
}

buildx buildx true compression=uncompressed
buildx buildx-gzip false compression=gzip,force-compression=true,oci-mediatypes=false
buildx buildx-zstd false compression=zstd,force-compression=true
docker load -i out/buildx-gzip.tar
docker save --platform wasip1/wasm -o out/docker.tar "$NAME"

podman build --platform wasip1/wasm -t "$NAME" .
podman save --format oci-archive -o out/podman-gzip.tar "$NAME"
podman save --uncompressed --format oci-archive -o out/podman.tar "$NAME"

for FILE in out/*.tar; do
    gzip -9nc "$FILE" > "$DATA/$(basename "$FILE").gz"
done

rm -r "$DIR"
