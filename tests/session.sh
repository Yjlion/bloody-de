#!/bin/sh
# Starts the whole desktop the way a login does and uses it. Runs without tests/headless.sh, because
# bloody-session starts the compositor itself. BIN holds the programs as bloody-*.
set -u
export LC_ALL=C.UTF-8 XDG_RUNTIME_DIR=$(mktemp -d) HOME=$(mktemp -d)
chmod 700 "$XDG_RUNTIME_DIR"
export WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman LIBGL_ALWAYS_SOFTWARE=1 VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
unset DISPLAY WAYLAND_DISPLAY 2>/dev/null; export XDG_CONFIG_HOME=$HOME/.config
out=${LOGS:-/tmp}; export PATH="$BIN:$PATH"
mkdir -p "$HOME/Desktop/Project" "$HOME/.config/autostart" "$HOME/.config/bloody-de" "$HOME/.local/share/applications"
echo hello > "$HOME/Desktop/notes.txt"
printf '[Desktop Entry]\nType=Application\nName=Marker\nExec=touch %s/autostarted\n' "$HOME" > "$HOME/.config/autostart/a.desktop"
printf '[Desktop Entry]\nType=Application\nName=No\nHidden=true\nExec=touch %s/hidden\n' "$HOME" > "$HOME/.config/autostart/b.desktop"
printf '[Desktop Entry]\nType=Application\nName=Zebra Tester\nCategories=Utility;\nIcon=utilities-terminal\nExec=touch %s/launched\n' "$HOME" > "$HOME/.local/share/applications/zebra.desktop"
printf '[region]\nlanguage = "%s"\n[appearance]\nmode = "%s"\naccent = "%s"\n[keyboard]\nlayouts = ["us", "de"]\n' "${UI_LANG:-en}" "${MODE:-dark}" "${ACCENT:-#3584e4}" > "$HOME/.config/bloody-de/settings.toml"
export XDG_DATA_DIRS=$BLOODY_DATA/../share:/usr/local/share:/usr/share
export LOGS=$out; . tests/system.sh; export sys
exec dbus-run-session -- sh -c '
set -u; out=$1; code=0
fail() { echo "FAIL: $*"; code=1; }
. tests/audio.sh
bloody-session > "$out/session-out.txt" 2>&1 & s=$!
for i in $(seq 1 100); do [ -S "$XDG_RUNTIME_DIR/wayland-0" ] && break; sleep 0.1; done
export WAYLAND_DISPLAY=wayland-0
gdbus wait --session --timeout 10 org.bloody.Panel || fail "no panel"
where() { python3 tests/a11y.py "$1" --where "$2" "$3" "$4"; }
sleep 1.5
bar=$((720 - 46))
if [ -z "${LOOK:-}" ]; then
  [ -e "$HOME/autostarted" ] || fail "autostart did not run"
  [ -e "$HOME/hidden" ] && fail "a hidden autostart entry ran"
fi
$PROBE pointer 1280x720 640,300 w10
grim "$out/desk${TAG:-}.png"
if [ -z "${LOOK:-}" ]; then
  # Right-click the background and choose "New folder"; then the same menu on the text file.
  python3 tests/a11y.py bloody-desktop > "$out/desktop-tree.txt" || fail "desktop tree"
  $PROBE pointer 1280x720 r700,200 w500; grim "$out/desk-context.png"
  $PROBE pointer 1280x720 $(where bloody-desktop 0 0 "New folder") w700
  [ -d "$HOME/Desktop/New folder" ] || fail "the desktop menu made no folder"
  $PROBE pointer 1280x720 r$(where bloody-desktop 0 0 notes.txt) w400
  $PROBE pointer 1280x720 $(where bloody-desktop 0 0 "Move to trash") w700
  [ -e "$HOME/.local/share/Trash/files/notes.txt" ] || fail "the desktop menu moved nothing to the trash"
fi
$SMOKE window 60 & w1=$!
$SMOKE controls 60 ${MODE:-dark} & w2=$!
sleep 1.5
bloody-panel menu; sleep 1.2; grim "$out/desk-menu${TAG:-}.png"
if [ -z "${LOOK:-}" ]; then
  # Type a search and press Enter.
  $PROBE keys w200 44 18 48 w400 28 w500
  [ -e "$HOME/launched" ] || fail "the menu did not start a program"
fi
bloody-panel status; sleep 0.8; grim "$out/desk-status${TAG:-}.png"; python3 tests/a11y.py bloody-panel > "$out/panel-tree${TAG:-}.txt" || fail "panel tree"
bloody-panel network; sleep 1.6; grim "$out/desk-network${TAG:-}.png"
if [ -z "${LOOK:-}" ]; then
  called() { grep -F -- "$1" "$sys/calls" > /dev/null || fail "the system was not asked for: $1"; }
  shows() { python3 tests/a11y.py bloody-panel | grep -F -- "$1" > /dev/null || fail "the panel does not show $1"; }
  press() { python3 tests/a11y.py "$@" || fail "pressing $*"; }
  python3 tests/a11y.py bloody-panel > "$out/panel-network-tree.txt" || fail "network menu tree"
  shows "Network. Connected"; shows "1 document waiting to be printed"
  press bloody-panel --press "VPN: Work"; called "ActivateConnection"
  press bloody-panel --press "Airplane mode"; called "Set WirelessEnabled False"; called "Set Powered False"; sleep 0.8; press bloody-panel --press "Airplane mode"
  # Without a saved password the settings take over, with the question open.
  sleep 0.8; press bloody-panel --press "Garden: Password"; sleep 1.8
  $PROBE type "correct horse"; $PROBE keys w100 28 w1200; called "correct horse"; kill $(pidof bloody-settings); shows "Network. Connected: Garden"
  bloody-panel network; sleep 0.8; press bloody-panel --press "Garden: Connected"; called DeactivateConnection
fi
bloody-panel bluetooth; sleep 0.8; grim "$out/desk-bluetooth${TAG:-}.png"
if [ -z "${LOOK:-}" ]; then
  press bloody-panel --press "Headphones · 70%: Not connected"; called "Connect []"; sleep 0.8; shows "Headphones · 70%: Connected"
fi
bloody-panel calendar; sleep 0.6; grim "$out/desk-calendar${TAG:-}.png"
bloody-panel power; sleep 0.6; grim "$out/desk-power${TAG:-}.png"
if [ -z "${LOOK:-}" ]; then
  # Presses beside the entries keep the menu; an entry works; a press outside closes the menu.
  $PROBE pointer 1280x720 1020,455 w300; where bloody-panel 0 0 "Shut down" > /dev/null || fail "a press inside the menu closed it"
  $PROBE pointer 1280x720 $(where bloody-panel 0 0 "Restart") w400; where bloody-panel 0 0 Cancel > /dev/null || fail "the power menu did not ask"
  $PROBE pointer 1280x720 200,100 w400
  python3 tests/a11y.py bloody-panel | grep -q "Panel menu" && fail "a press outside did not close the menu"
fi
$PROBE pointer 1280x720 200,100 w400
if [ -z "${LOOK:-}" ]; then
  # The theme for the accent was made at login. A new accent gets its own, and the pointer changes with it.
  icons=$HOME/.local/share/icons
  python3 tests/theme.py Bloody || fail "the theme in the packages"
  python3 tests/theme.py Bloody-3584e4 || fail "the theme for the accent"
  grim -c "$out/desk-pointer1.png"
  sed -i "s/#3584e4/#3a944a/" "$HOME/.config/bloody-de/settings.toml"
  for i in $(seq 1 100); do grep -q "XCURSOR_THEME=Bloody-3a944a" "$XDG_RUNTIME_DIR/bloody-de/labwc/environment" && break; sleep 0.1; done
  echo "the theme for a new accent took about ${i}00 ms"
  python3 tests/theme.py Bloody-3a944a || fail "the theme for another accent"
  [ -e "$icons/Bloody-3584e4" ] && fail "the theme for the old accent is still there"
  $PROBE pointer 1280x720 210,110 w800; grim -c "$out/desk-pointer2.png"
  cmp -s "$out/desk-pointer1.png" "$out/desk-pointer2.png" && fail "the pointer did not change"
  bloody-session next-layout; sleep 1
  grep -q "XKB_DEFAULT_LAYOUT=de,us" "$XDG_RUNTIME_DIR/bloody-de/labwc/environment" || fail "the keyboard layout did not change"
  grep -q "current = 1" "$HOME/.config/bloody-de/settings.toml" || fail "the layout was not saved"
  p=$(pidof bloody-panel | cut -d" " -f1); kill -9 "$p"; sleep 2.5
  gdbus wait --session --timeout 5 org.bloody.Panel || fail "the panel was not started again"
  sleep 0.5; bloody-session lock; gdbus wait --session --timeout 5 org.bloody.Lock || fail "no lock screen"
  kill -9 $(pidof bloody-lock | cut -d" " -f1); sleep 0.3
  gdbus wait --session --timeout 5 org.bloody.Lock || fail "the lock screen was not started again"
  sleep 0.6; grim "$out/desk-locked.png"
  $PROBE keys w200 31 18 46 19 18 20 28 w1500
  pidof bloody-lock >/dev/null && fail "the lock screen did not open"
fi
grim "$out/desk-end${TAG:-}.png"
bloody-session logout
for i in $(seq 1 30); do kill -0 $s 2>/dev/null || break; sleep 0.1; done
if kill -0 $s 2>/dev/null; then fail "logging out did not end the session"; kill -9 $s; fi
kill -9 $audio_pids 2>/dev/null
cat "$out/session-out.txt" | grep -i "bloody" | head -20
[ $code = 0 ] && echo "ok: session"
exit $code' sh "$out"
