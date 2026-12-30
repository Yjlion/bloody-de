#!/bin/sh
# Signs in through the greeter and unlocks the lock screen with real PAM. Run by tests/headless.sh in a
# container with tests/data mounted over /etc (see tests/run.sh).
set -u
export LC_ALL=C.UTF-8 BLOODY_DATA=${BLOODY_DATA:-$PWD/out/data} XDG_DATA_DIRS=$PWD/tests/data:/usr/share
out=${LOGS:-/tmp}; probe=${PROBE:-out/probe}; code=0
work=$(mktemp -d)
export BLOODY_GREETER_STATE=$work GREETD_SOCK=$work/greetd
rm -f "$out/greetd.jsonl"
python3 tests/greetd.py "$GREETD_SOCK" "$out/greetd.jsonl" & fake=$!
fail() { echo "FAIL: $*"; code=1; }
where() { python3 tests/a11y.py "$1" --where 0 0 "$2"; }
click() { $probe pointer 1280x720 "$@"; }
sleep 0.3
ps_app() { # program: waits until it is on the accessibility bus
    for i in $(seq 1 60); do python3 tests/a11y.py "$1" --where 0 0 "$2" >/dev/null 2>&1 && return; sleep 0.1; done; fail "$1 never showed $2"
}

${GREETER:-out/greeter} & g=$!
ps_app greeter "Someone else"
sleep 0.5; grim "$out/greeter-users.png"
click "$(where greeter "Ana Díaz")" w300
# A wrong password first: "sx", Enter.
$probe keys w300 31 45 28 w900
grim "$out/greeter-wrong.png"
python3 tests/a11y.py greeter > "$out/greeter-tree.txt" || fail "greeter accessibility tree"
# Arabic, with the keyboard open.
click "$(where greeter "Language: English")" w400; grim "$out/greeter-lang.png"
click "$(where greeter "العربية")" w500
kb=$(python3 tests/a11y.py greeter --where 0 0 "لوحة المفاتيح على الشاشة" 2>/dev/null || where greeter "On-screen keyboard")
click "$kb" w600; grim "$out/greeter-osk.png"
# The right one, on the on-screen keyboard only.
for k in s e c r e t; do click "$(where greeter $k)"; done
grim "$out/greeter-typed.png"
enter=$(python3 tests/a11y.py greeter --where 0 0 "إدخال" 2>/dev/null || where greeter Enter)
click "$enter" w100
for i in $(seq 1 30); do kill -0 $g 2>/dev/null || break; sleep 0.1; done
if kill -0 $g 2>/dev/null; then fail "the greeter is still running"; kill $g; else wait $g || fail "the greeter failed"; fi
kill $fake
grep -q '"start_session", "cmd": \["bloody-session"\]' "$out/greetd.jsonl" || fail "no session was started"
grep -q 'BLOODY_LANGUAGE=ar' "$out/greetd.jsonl" || fail "the language was not passed on"
grep -q '^user = "ana"' "$work/state.toml" || fail "the greeter forgot who signed in"

lock() { ${LOCK:-out/lock} & l=$!; for i in $(seq 1 60); do gdbus wait --session --timeout 1 org.bloody.Lock 2>/dev/null && break; done; }
lock; sleep 0.8; grim "$out/lock.png"
${LOCK:-out/lock} || fail "a second locker must leave quietly"
$probe keys w300 31 45 28 w4000
grim "$out/lock-wrong.png"
kill -0 $l 2>/dev/null || fail "a wrong password unlocked the screen"
kill -9 $l; sleep 0.6; grim "$out/lock-killed.png"
lock; sleep 0.8
# Wrong, then right, in the same locker.
$probe keys w300 31 45 28 w4000
$probe keys w300 31 18 46 19 18 20 28 w500
for i in $(seq 1 40); do kill -0 $l 2>/dev/null || break; sleep 0.1; done
if kill -0 $l 2>/dev/null; then fail "the right password did not unlock"; kill -9 $l; else wait $l || fail "the locker failed"; fi
sleep 0.3; grim "$out/lock-open.png"
[ $code = 0 ] && echo "ok: signin"
exit $code
