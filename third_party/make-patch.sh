#!/bin/sh
# Rewrites third_party/patches/bloody.patch from local edits in third_party/ui.
# Usage: third_party/make-patch.sh /path/to/blood-checkout
set -eu
src=$(cd "$1" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/t/patches" "$tmp/build"
cp "$here/../build/versions.env" "$tmp/build/"
cp "$here/sync-ui.sh" "$tmp/t/"
"$tmp/t/sync-ui.sh" "$src" > /dev/null
mv "$tmp/t/ui" "$tmp/a" && cp -r "$here/ui" "$tmp/b"
(cd "$tmp" && diff -ruN a b) > "$here/patches/bloody.patch" || [ $? -eq 1 ]
echo "$(grep -c '^diff' "$here/patches/bloody.patch") files changed"
