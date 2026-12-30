#!/bin/sh
# Types into another window by clicking the on-screen keyboard. Run by tests/headless.sh.
set -u
export LC_ALL=C.UTF-8 BLOODY_DATA=${BLOODY_DATA:-$PWD}
probe=${PROBE:-out/probe}; code=0
mkdir -p "$XDG_CONFIG_HOME/bloody-de"
printf '[region]\nlanguage = "en"\n[keyboard]\nlayouts = ["us", "ara"]\n' > "$XDG_CONFIG_HOME/bloody-de/settings.toml"
${SMOKE:-out/smoke} controls 25 & p=$!
${KEYBOARD:-out/keyboard} show & k=$!
sleep 2
where() { python3 tests/a11y.py "$@"; }
where keyboard > "${LOGS:-/tmp}/osk-tree.txt" || code=1
# The keyboard sits at the bottom of the 1280x720 screen. The window with the field is centred above it.
top=$((720 - $(where keyboard --where 0 0 Space | sed 's/.*,//') - 26))
set -- $(where keyboard --where 0 $top h i Shift Space e Backspace "Next keyboard layout")
grim "${SHOT_OSK:-/tmp/osk.png}"
$probe keys 15 15 15 15 & sleep 0.8
# "h i", then a held "e" for its variants.
$probe pointer 1280x720 "$3" "$1" "$2" "$4" w100 "+$5" w900 "-$5" w200 & wait $!
grim "${SHOT_OSK2:-/tmp/osk2.png}"
set -- "$@" $(where keyboard --where 0 $top é)
$probe pointer 1280x720 "$8" w200 "$7" w200 "$1" & wait $!
where smoke --text "Your name" "AdaHi éا" || code=1
$probe pointer 1280x720 "$6" w100 & wait $!
where smoke --text "Your name" "AdaHi é" || code=1
${KEYBOARD:-out/keyboard} hide; sleep 0.4
grim "${SHOT_OSK3:-/tmp/osk3.png}"
${KEYBOARD:-out/keyboard} quit; sleep 0.5
if kill -0 $k 2>/dev/null; then echo "FAIL: the keyboard did not quit"; code=1; fi
kill $p $k 2>/dev/null; wait 2>/dev/null
[ $code = 0 ] && echo "ok: osk"
exit $code
