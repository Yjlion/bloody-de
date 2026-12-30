#!/bin/sh
# Recreates third_party/ui from a pinned Blood checkout plus third_party/patches/*.patch.
# Usage: third_party/sync-ui.sh /path/to/blood-checkout
set -eu
src=$(cd "$1" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
. "$here/../build/versions.env"
[ "$(git -C "$src" rev-parse HEAD)" = "$BLOOD_COMMIT" ] || { echo "checkout is not $BLOOD_COMMIT" >&2; exit 1; }

out="$here/ui"
rm -rf "$out" && mkdir -p "$out"
# Linux only: other platforms' hosts, optional packages and upstream tests stay out.
(cd "$src/pkg/ui" && tar cf - \
    --exclude='*_tests.blood' --exclude='*_test.c' --exclude='AGENTS.md' \
    --exclude=./android --exclude=./ios --exclude=./web --exclude=./win --exclude=./terminal \
    --exclude=./examples --exclude=./desktop \
    --exclude=./linux/smoke_linux.c --exclude=./linux/smoke_x11_alpha.c \
    --exclude='./mac/*.m' --exclude='./mac/*.metal*' .) | tar xf - -C "$out"
cp "$src/LICENSE" "$out/LICENSE"
for p in "$here"/patches/*.patch; do
    [ -e "$p" ] || continue
    patch -s -d "$out" -p1 < "$p"
done
echo "third_party/ui is Blood $BLOOD_VERSION pkg/ui plus $(ls "$here"/patches/*.patch 2>/dev/null | wc -l) patches"
