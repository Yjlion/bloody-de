#!/bin/sh
# Virtual keyboard and idle checks, run by tests/headless.sh. Needs ${PROBE:-out/probe}.
set -eu
export LC_ALL=C.UTF-8
export T=$(mktemp -d)
fail=0
typed() { # name, expected text, probe arguments...
    name=$1 want=$2; shift 2
    rm -f $T/typed
    foot -o main.initial-window-size-chars=40x5 sh -c 'stty raw -echo; : > $T/typed; timeout --foreground 2 cat > $T/typed' 2>/dev/null & f=$!
    for i in $(seq 1 50); do [ -e $T/typed ] && break; sleep 0.1; done
    sleep 0.5
    ${PROBE:-out/probe} "$@"
    wait $f || true
    got=$(cat $T/typed)
    if [ "$got" = "$want" ]; then echo "ok: $name"; else echo "FAIL: $name: got '$got', want '$want'"; fail=1; fi
}
typed "layouts" "asAشسِ" type-layouts
typed "any characters" "é你ñ😀ж" type "é你ñ😀ж"
${PROBE:-out/probe} idle > $T/idle & p=$!
sleep 1; ${PROBE:-out/probe} type x; wait $p
if [ "$(tr '\n' ' ' < $T/idle)" = "idle active idle " ]; then echo "ok: idle"; else echo "FAIL: idle: $(cat $T/idle)"; fail=1; fi
exit $fail
