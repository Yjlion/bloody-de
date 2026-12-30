#!/bin/sh
# gdbus calls a Blood service on a private bus. Needs out/probe.
set -eu
export LC_ALL=C.UTF-8
${PROBE:-out/probe} dbus-serve & pid=$!
gdbus wait --session --timeout 5 org.bloody.Probe
call() { m=$1; shift; gdbus call --session -d org.bloody.Probe -o / -m "org.bloody.Probe.$m" "$@"; }
got=$(call Echo 'héllo' '{"k": <uint32 5>, "l": <["a","b"]>}' '(int64 -7, true)')
want="('héllo', {'k': <uint32 5>, 'l': <['a', 'b']>}, (int64 -7, true))"
[ "$got" = "$want" ] || { echo "echo mismatch: $got"; exit 1; }
if call Nope 2>/dev/null; then echo "unknown method accepted"; exit 1; fi
call Quit >/dev/null
wait $pid
echo "ok: dbus"
