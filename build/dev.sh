#!/bin/sh
# Runs a command in the Debian builder with this checkout mounted: build/dev.sh blood check
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
exec docker run --rm -i --init --user "$(id -u):$(id -g)" \
    -v "$root:/src" -v bloody-de-cache:/cache -w /src \
    -e HOME=/cache/home -e XDG_CACHE_HOME=/cache/xdg -e BLOOD_PKG_CACHE=/cache/pkgs \
    -e BLOOD_CC=/src/build/toolchain/clang -e BLOOD_TOOLCHAIN=local \
    -e BLOODY_RPATH="${BLOODY_RPATH:-/opt/wgpu/lib}" -e BLOOD_CPU="${BLOOD_CPU:-}" \
    ${BLOODY_DOCKER_ARGS:-} "${BLOODY_IMAGE:-bloody-de/debian}" "$@"
