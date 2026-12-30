#!/bin/sh
# Accessibility tree check, run by tests/headless.sh. Needs out/smoke and out/probe.
set -eu
export LC_ALL=C.UTF-8
${PROBE:-out/probe} keys w15000 & k=$!
${SMOKE:-out/smoke} controls 14 & p=$!
sleep 1.5
if python3 tests/a11y.py smoke --exercise; then code=0; else code=1; fi
kill $p $k 2>/dev/null || true; wait 2>/dev/null || true
exit $code
