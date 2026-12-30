#!/bin/sh
# Checks what Orca says about tests/smoke's controls. Run by tests/headless.sh; needs out/smoke and out/probe.
# Speech goes to speech-dispatcher's generic module running `true` (sd_dummy hangs on cancel in Debian 13); Orca logs every phrase.
set -u
export LC_ALL=C.UTF-8 HOME=$(mktemp -d)
export XDG_CONFIG_HOME=$HOME/.config XDG_DATA_HOME=$HOME/.local/share XDG_CACHE_HOME=$HOME/.cache
mkdir -p "$XDG_CONFIG_HOME/speech-dispatcher/modules"
printf 'AddModule "generic" "sd_generic" "silent.conf"\nDefaultModule generic\n' > "$XDG_CONFIG_HOME/speech-dispatcher/speechd.conf"
printf 'GenericExecuteSynth "true"\nAddVoice "en" "MALE1" "x"\nDefaultVoice "x"\n' > "$XDG_CONFIG_HOME/speech-dispatcher/modules/silent.conf"
# Debian's speech-dispatcher blocks every client when there is no sound server.
. tests/audio.sh
log=${ORCA_LOG:-$HOME/orca.log}
rm -f "$log"
# Orca buffers its log and drops the tail when stopped; open it line by line instead.
mkdir "$HOME/py" && cat > "$HOME/py/sitecustomize.py" <<'PY'
import builtins, os
real = builtins.open
def line_buffered(file, mode="r", buffering=-1, *rest, **kw):
    return real(file, mode, 1 if file == os.environ["ORCA_DEBUG_LOG"] and "b" not in mode else buffering, *rest, **kw)
builtins.open = line_buffered
PY
PYTHONPATH="$HOME/py" ORCA_DEBUG_LOG="$log" orca --replace --debug-file="$log" > "$log.out" 2>&1 & o=$!
for i in $(seq 1 100); do grep -q "SPEECH OUTPUT" "$log" 2>/dev/null && break; sleep 0.1; done
${SMOKE:-out/smoke} controls 40 & p=$!
# Keys sent before the window has the focus would be lost.
for i in $(seq 1 150); do grep -q "SPEECH OUTPUT.*Smoke frame" "$log" 2>/dev/null && break; sleep 0.1; done
# Tab through the window, type, press the button with Space, then Orca's own "tell the time" (Insert+T), then a password.
${PROBE:-out/probe} keys w1000 15 w700 15 w700 15 w700 15 w700 30 w500 +110 w100 20 w100 -110 w1500 57 w500 15 w900 44 w700
# Orca first: it blocks on speech if the sound server goes away before it.
kill $p $o 2>/dev/null
for i in $(seq 1 30); do kill -0 $o 2>/dev/null || break; sleep 0.1; done
kill -9 $o $audio_pids 2>/dev/null
grep -h "SPEECH OUTPUT" "$log" | sed "s/^[0-9:. ]*- *//; s/^SPEECH OUTPUT: //; s/ *{'established.*//" | tee "$HOME/said"
code=0
for want in "Save 0 .*button" "Remember check box checked" "Your name .*Ada" "^'a'" "[0-9]:[0-9][0-9]" "Password .*password text"; do
    grep -q "$want" "$HOME/said" || { echo "FAIL: Orca did not say: $want"; code=1; }
done
if grep -qi "'z'" "$HOME/said" || grep -q "keyval_name.*'z'\|event_string.*'z'" "$log"; then echo "FAIL: Orca saw a password character"; code=1; fi
[ $code = 0 ] && echo "ok: orca"
exit $code
