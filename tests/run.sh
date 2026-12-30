#!/bin/sh
# Builds the test programs and runs every headless check in one builder image, a few at a time.
# Usage: tests/run.sh debian|arch
set -u
d=$1; root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
out=out/$d; mkdir -p "$out"
export BLOODY_IMAGE=bloody-de/$d
build/dev.sh sh -c "blood build probe.main -o $out/probe && blood build smoke.main -o $out/smoke" || exit 1
check() { # name, command...
    n=$1; shift
    build/dev.sh env PROBE="$out/probe" SMOKE="$out/smoke" ORCA_LOG="$out/orca-debug.txt" SHOT="$out/ime.png" timeout -k 2 75 "$@" > "$out/$n.log" 2>&1
    echo $? > "$out/$n.code"
}
check input tests/headless.sh tests/input.sh & check a11y tests/headless.sh tests/a11y.sh & wait
check orca tests/headless.sh tests/orca.sh & check dbus dbus-run-session -- sh tests/dbus.sh & check ime tests/headless.sh tests/ime.sh & wait
bad=0
for n in input a11y orca dbus ime; do
    if [ "$(cat "$out/$n.code")" = 0 ]; then echo "$d: $n ok"; else echo "$d: $n FAILED"; tail -n 25 "$out/$n.log"; bad=1; fi
done
exit $bad
