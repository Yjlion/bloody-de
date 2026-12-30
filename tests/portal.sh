#!/bin/sh
# Programs of all kinds get our dialogs and colours through the real portal service.
set -u
export LC_ALL=C.UTF-8 HOME=$(mktemp -d) XDG_CURRENT_DESKTOP=Bloody XDG_DATA_HOME=$(mktemp -d); out=${LOGS:-/tmp}; code=0
data=$(mktemp -d); mkdir -p "$data/xdg-desktop-portal/portals" "$XDG_DATA_HOME/applications" "$HOME/Texts" "$XDG_CONFIG_HOME/bloody-de"
cp session/portal/bloody.portal "$data/xdg-desktop-portal/portals/"; cp /usr/share/xdg-desktop-portal/portals/wlr.portal "$data/xdg-desktop-portal/portals/"
sed 's/^default=gtk/default=bloody/; s/;gtk$//' session/portal/bloody-portals.conf > "$data/xdg-desktop-portal/bloody-portals.conf"
export XDG_DATA_DIRS="$data:/usr/share"
printf '[region]\nlanguage = "%s"\n[appearance]\nmode = "dark"\naccent = "#ff0000"\n' "${UI_LANG:-en}" > "$XDG_CONFIG_HOME/bloody-de/settings.toml"
for n in one two; do echo $n > "$HOME/Texts/$n.txt"; done; echo x > "$HOME/Texts/data.bin"
printf '[Desktop Entry]\nType=Application\nName=Reader\nExec=sh -c "echo %%u > %s/read"\nMimeType=text/plain;x-scheme-handler/note;\n' "$HOME" > "$XDG_DATA_HOME/applications/reader.desktop"
sed 's/Reader/Writer/; s/read"/written"/' "$XDG_DATA_HOME/applications/reader.desktop" > "$XDG_DATA_HOME/applications/writer.desktop"
printf '[MIME Cache]\nx-scheme-handler/note=reader.desktop;writer.desktop;\n' > "$XDG_DATA_HOME/applications/mimeinfo.cache"
fail() { echo "FAIL: $*"; code=1; }
keys() { $PROBE keys "$@"; }
has() { python3 tests/a11y.py bloody-portal | grep -F -- "$1" > /dev/null || fail "the dialog does not show $1"; }
ask() { python3 tests/portal.py "$@" > "$out/portal-answer.txt" 2>&1 & asked=$!; sleep 2; }
got() { wait $asked; [ "$(cat "$out/portal-answer.txt")" = "$1" ] || fail "answer: $(cat "$out/portal-answer.txt"), want: $1"; }
. tests/audio.sh # Screen pictures go through PipeWire.
dbus-update-activation-environment WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_DATA_DIRS HOME
"$BIN/bloody-portal" & ours=$!
gdbus wait --session --timeout 10 org.freedesktop.impl.portal.desktop.bloody || fail "our side did not start"
for p in /usr/libexec/xdg-desktop-portal /usr/lib/xdg-desktop-portal; do [ -x $p ] && { $p -v > "$out/portal-service.log" 2>&1 & service=$!; break; }; done
gdbus wait --session --timeout 10 org.freedesktop.portal.Desktop || fail "the portal service did not start"

python3 tests/portal.py look > "$out/portal-look.txt" 2>&1; grep -q "'color-scheme': 1" "$out/portal-look.txt" && grep -q "'accent-color': \['1.0', '0.0', '0.0'\]" "$out/portal-look.txt" || fail "colours: $(cat "$out/portal-look.txt")"
python3 tests/portal.py watch 3 > "$out/portal-watch.txt" & watch=$!; sleep 1; sed -i 's/dark/light/' "$XDG_CONFIG_HOME/bloody-de/settings.toml"; wait $watch
grep -q "'color-scheme', 2" "$out/portal-watch.txt" || fail "no word about the light mode: $(cat "$out/portal-watch.txt")"

ask open "$HOME/Texts"; grim "$out/portal-open.png"; has "Pick a text"; has "Take it"; python3 tests/a11y.py bloody-portal > "$out/portal-tree.txt" || fail "tree"; grep -q "data.bin" "$out/portal-tree.txt" && fail "the filter lets everything through"
python3 tests/a11y.py bloody-portal --press Convert "Encoding: Unicode"; $PROBE type two; keys w200 28
got "0 {'choices': [['crlf', 'true'], ['enc', 'l1']], 'current_filter': ['Texts', [[1, 'text/plain']]], 'uris': ['file://$HOME/Texts/two.txt']}"
ask many "$HOME/Texts"; keys +29 30 -29 w200 28; wait $asked; grep -q "one.txt.*two.txt" "$out/portal-answer.txt" || fail "several files: $(cat "$out/portal-answer.txt")"
ask open "$HOME/Texts"; keys 1; got "1 {'uris': []}"
ask folder "$HOME/Texts"; python3 tests/a11y.py bloody-portal --press Choose; got "0 {'uris': ['file://$HOME/Texts']}"
ask save "$HOME/Texts"; has "Save the résumé"; keys 28; got "0 {'uris': ['file://$HOME/Texts/r%C3%A9sum%C3%A9%201.txt']}"
echo old > "$HOME/Texts/a.txt"; ask names "$HOME/Texts"; python3 tests/a11y.py bloody-portal --press Choose; got "0 {'uris': ['file://$HOME/Texts/a%20%282%29.txt', 'file://$HOME/Texts/b.txt']}"
# A program that goes away takes its dialog along.
ask open "$HOME/Texts"; kill $asked; sleep 1; python3 tests/a11y.py bloody-portal 2>/dev/null | grep -q "Pick a text" && fail "the dialog stayed without its program"
ask app note:hello; grim "$out/portal-app.png"; has Reader; python3 tests/a11y.py bloody-portal --press Writer; sleep 1; [ "$(cat "$HOME/written" 2>/dev/null)" = note:hello ] || fail "the chosen program did not start: $(ls "$HOME"; cat "$out/portal-answer.txt")"
ask access; grim "$out/portal-access.png"; has "Use the camera?"; python3 tests/a11y.py bloody-portal --press "Let it"; got "0 {'choices': []}"
ask access; keys 28; got "1 {}"
ask shot; wait $asked; grep -q "^0 .*uri.*png" "$out/portal-answer.txt" || fail "screenshot: $(cat "$out/portal-answer.txt")"
kill -9 $ours $service $audio_pids 2>/dev/null
[ $code = 0 ] && echo "ok: portal"
exit $code
