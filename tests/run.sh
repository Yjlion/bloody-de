#!/bin/sh
# Builds the test programs and runs every headless check in one builder image, a few at a time.
# Usage: tests/run.sh debian|arch
set -u
d=$1; root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
out=out/$d; mkdir -p "$out"
export BLOODY_IMAGE=bloody-de/$d
python3 tests/catalogs.py || exit 1
build/dev.sh sh -c "set -e; mkdir -p $out/bin
for p in probe smoke; do blood build \$p.main -o $out/\$p; done
for p in greeter keyboard lock session panel desktop polkit calc view edit terminal files settings packages flatpak portal characters hardware archive passwords player documents web; do blood build \$p.main -o $out/bin/bloody-\$p; done
for p in greeter keyboard lock; do cp $out/bin/bloody-\$p $out/\$p; done" || exit 1
# What the packages install under /usr/share/bloody-de.
rm -rf "$out/data"; mkdir -p "$out/data"; cp -r locale session/wallpapers "$out/data/"; cp VERSION "$out/data/version"
build/dev.sh sh -c "python3 session/theme/make.py $out/share/icons/Bloody $out/data/cursors $out/boot && python3 session/characters.py $out/data/characters.txt && $out/bin/bloody-session theme cursors $out/data/cursors $out/share/icons/Bloody/cursors" || exit 1
# Test accounts and the lock screen's PAM rules, for tests/signin.sh only.
# The tests sign in as whoever runs them.
sed "s/^ana:x:1000:1000/ana:x:$(id -u):$(id -g)/; s/^boris:x:1001:1001/boris:x:2001:2001/" tests/data/passwd > "$out/passwd"
accounts="-v $root/$out/passwd:/etc/passwd:ro -v $root/tests/data/shadow:/etc/shadow:ro -v $root/session/pam/bloody-lock.$d:/etc/pam.d/bloody-lock:ro"
check() { # name, command...
    n=$1; shift
    build/dev.sh env BLOODY_DATA="/src/$out/data" BIN="/src/$out/bin" GREETER="$out/greeter" LOCK="$out/lock" PROBE="$out/probe" SMOKE="$out/smoke" KEYBOARD="$out/keyboard" ORCA_LOG="$out/orca-debug.txt" SHOT="$out/ime.png" SHOT_OSK="$out/osk.png" SHOT_OSK2="$out/osk2.png" SHOT_OSK3="$out/osk3.png" LOGS="$out" timeout -k 2 ${LIMIT:-150} "$@" > "$out/$n.log" 2>&1
    echo $? > "$out/$n.code"
}
check input tests/headless.sh tests/input.sh & check a11y tests/headless.sh tests/a11y.sh & check osk tests/headless.sh tests/osk.sh & wait
check orca tests/headless.sh tests/orca.sh & check dbus dbus-run-session -- sh tests/dbus.sh & check ime tests/headless.sh tests/ime.sh & wait
export BLOODY_DOCKER_ARGS=$accounts
check signin tests/headless.sh tests/signin.sh & check session sh tests/session.sh & wait
# GVfs shows its folders through FUSE. It closes every possible descriptor before it starts ssh, and Docker allows a billion.
sed "s|:/cache/home:|:/tmp/ana:|" "$out/passwd" > "$out/passwd-servers"
export BLOODY_DOCKER_ARGS="--ulimit nofile=1024:524288 --device /dev/fuse --cap-add SYS_ADMIN --security-opt apparmor=unconfined -v $root/$out/passwd-servers:/etc/passwd:ro -v $root/tests/data/shadow:/etc/shadow:ro"
check servers tests/headless.sh tests/servers.sh & { timeout 150 tests/near.sh "$d" > "$out/near.log" 2>&1; echo $? > "$out/near.code"; } & wait
# The settings show the firewall's page where firewalld is installed.
export BLOODY_DOCKER_ARGS="-v $root/tests/data/firewalld.service:/usr/lib/systemd/system/firewalld.service:ro"
check portal tests/headless.sh tests/portal.sh
some() { for a; do check $a env APPS=$a tests/headless.sh tests/apps.sh & done; wait; }
some calc view edit; some terminal files drag; some menubar settings admin; some packages flatpaks characters; some hardware archive passwords; some player documents
# The browser locks pages in with Bubblewrap, which needs what Docker keeps from its containers.
export BLOODY_DOCKER_ARGS="--security-opt seccomp=unconfined --security-opt apparmor=unconfined --security-opt systempaths=unconfined"
LIMIT=300; some web; LIMIT=150
export BLOODY_DOCKER_ARGS=
bad=0
for n in input a11y osk orca dbus ime signin session calc view edit terminal files drag menubar servers near settings admin packages flatpaks portal characters hardware archive passwords player documents web; do
    if [ "$(cat "$out/$n.code")" = 0 ]; then echo "$d: $n ok"; else echo "$d: $n FAILED"; tail -n 25 "$out/$n.log"; bad=1; fi
done
exit $bad
