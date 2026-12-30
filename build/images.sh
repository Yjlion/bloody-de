#!/bin/sh
# Builds one image: wgpu, debian or arch.
set -eu
cd "$(dirname "$0")"
. ./versions.env
exec docker build -f "$1.Dockerfile" -t "bloody-de/$1" \
    --build-arg BLOOD_VERSION="$BLOOD_VERSION" --build-arg BLOOD_SHA256="$BLOOD_SHA256" \
    --build-arg WGPU_NATIVE_TAG="$WGPU_NATIVE_TAG" --build-arg WGPU_NATIVE_COMMIT="$WGPU_NATIVE_COMMIT" .
