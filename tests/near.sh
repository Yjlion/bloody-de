#!/bin/sh
# The real Avahi between two computers: one container announces an SFTP server, another finds it in the file manager.
# Usage, outside the builder and after the programs are built: tests/near.sh debian|arch
set -u
case "${2:-}" in
far)
    mkdir -p /run/dbus; dbus-daemon --system --fork --nopidfile; avahi-daemon --no-drop-root --no-chroot --no-rlimits -D
    avahi-publish -s 'Werkstatt im Keller' _sftp-ssh._tcp 22 path=/srv & avahi-publish -s Gone _ftp._tcp 21 & gone=$!
    # It leaves when it is told to.
    while [ ! -e "$LOGS/near-leave" ]; do sleep 0.2; done; kill $gone; exec sleep 60;;
near)
    mkdir -p /run/dbus; dbus-daemon --system --fork --nopidfile; avahi-daemon --no-drop-root --no-chroot --no-rlimits -D; rm -f "$LOGS/near-leave"
    for i in $(seq 50); do avahi-browse -t _sftp-ssh._tcp 2>/dev/null | grep -q Werkstatt && break; sleep 0.2; done
    exec setpriv --reuid "$3" --regid "$4" --clear-groups tests/headless.sh tests/near.sh "$1" window;;
window)
    export XDG_DATA_HOME=$(mktemp -d); code=0; app=bloody-files
    fail() { echo "FAIL: $*"; grim "$LOGS/near-failed.png"; code=1; }
    sees() { for i in $(seq 60); do python3 tests/a11y.py $app 2>/dev/null | grep -F -- "$1" > /dev/null && return; sleep 0.1; done; fail "$app does not show $1"; }
    mkdir -p "$XDG_CONFIG_HOME/bloody-de"; printf '[region]\nlanguage = "en"\n' > "$XDG_CONFIG_HOME/bloody-de/settings.toml"
    "$BIN/bloody-files" /tmp & p=$!; sees "'Network'"; python3 tests/a11y.py $app --press Network; sees "Werkstatt im Keller, SFTP"; sees "Gone, FTP"; grim "$LOGS/near.png"
    touch "$LOGS/near-leave"; gone=
    for i in $(seq 60); do python3 tests/a11y.py $app | grep "Gone, FTP" > /dev/null || { gone=1; break; }; sleep 0.2; done
    [ -n "$gone" ] || fail "a server that left is still there"; sees "Werkstatt im Keller, SFTP"
    kill $p; [ $code = 0 ] && echo "ok: near"; exit $code;;
*)
    d=$1; root=$(cd "$(dirname "$0")/.." && pwd); net=bloody-near-$$; out=/src/out/$d
    rm -f "$root/out/$d/near-leave"
    docker network create "$net" > /dev/null || exit 1
    run() { n=$1; shift; docker run --rm --init --user 0:0 --network "$net" --name "$net-$n" --hostname "$n" -v "$root:/src" -w /src -e LOGS="$out" -e BIN="$out/bin" -e PROBE="$out/probe" -e BLOODY_DATA="$out/data" -e HOME=/tmp "$@"; }
    run far -d "bloody-de/$d" sh tests/near.sh "$d" far > /dev/null
    run near "bloody-de/$d" timeout -k 2 90 sh tests/near.sh "$d" near "$(id -u)" "$(id -g)"; code=$?
    docker kill "$net-far" > /dev/null; docker network rm "$net" > /dev/null
    exit $code;;
esac
