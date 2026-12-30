#!/bin/sh
# Composes Chinese text in our text field as an input method would. Run by tests/headless.sh.
set -eu
export LC_ALL=C.UTF-8
${PROBE:-out/probe} ime "ni hao" "你好" & m=$!
sleep 0.3
${SMOKE:-out/smoke} controls 12 & p=$!
sleep 1.2
# Tab to the text field, and keep the keyboard so that the window stays active.
${PROBE:-out/probe} keys 15 15 15 15 w9000 & k=$!
sleep 1.2; grim "${SHOT:-out/ime.png}" || true
code=0
wait $m || code=1
python3 tests/a11y.py smoke --text "Your name" "Ada你好" || code=1
kill $p $k 2>/dev/null || true; wait 2>/dev/null || true
exit $code
