#!/bin/sh
# Network folders and drives in the file manager: a real SFTP server through the real GVfs, and a drive from
# tests/drives.py. Runs under tests/headless.sh as "ana", whose password is "secret", and needs /dev/fuse.
set -u; export PATH="$BIN:$PATH"
export XDG_CONFIG_HOME=$(mktemp -d) XDG_DATA_HOME=$(mktemp -d) HOME=/tmp/ana; mkdir -p "$HOME"
out=${LOGS:-/tmp}; code=0; work=$(mktemp -d); app=bloody-files
fail() { echo "FAIL: $*"; code=1; }
# Each step needs the one before, so the first that is missing ends the test.
stop() { echo "waiting in $(cat /proc/$p/wchan)"; fail "$@"; shot servers-failed; python3 tests/a11y.py $app | grep "label\|button\|item" | sed 's/ \[.*//'; kill $p $drives $sshd $mock; exit 1; }
shot() { grim "$out/$1.png"; }
keys() { $PROBE keys "$@"; }
sees() { for i in $(seq 40); do python3 tests/a11y.py $app 2>/dev/null | grep -F -- "$1" > /dev/null && return; sleep 0.1; done; stop "$app does not show $1"; }
press() { python3 tests/a11y.py $app --press "$@" || stop "pressing $*"; }

mkdir -p "$XDG_CONFIG_HOME/bloody-de" "$XDG_DATA_HOME/gvfs/remote-volume-monitors" "$work/stick"; echo hallo > "$work/stick/strand.txt"
printf '[region]\nlanguage = "en"\n' > "$XDG_CONFIG_HOME/bloody-de/settings.toml"
printf '[RemoteVolumeMonitor]\nName=Test\nDBusName=org.bloody.TestVolumeMonitor\n' > "$XDG_DATA_HOME/gvfs/remote-volume-monitors/test.monitor"
python3 tests/drives.py "$work" & drives=$!; . tests/system.sh
# The server.
ssh-keygen -q -t ed25519 -N '' -f "$work/key"
printf 'Port 2222\nHostKey %s/key\nUsePAM no\nPasswordAuthentication yes\nPubkeyAuthentication no\nPidFile none\nStrictModes no\nSubsystem sftp internal-sftp\n' "$work" > "$work/sshd"
$(command -v sshd || echo /usr/sbin/sshd) -D -e -f "$work/sshd" 2> "$out/sshd.log" & sshd=$!
far=$work/srv; mkdir -p "$far/Bilder und Töne/tief"; echo one > "$far/eins.txt"; echo two > "$far/zwei.txt"; ln -s eins.txt "$far/link.txt"; echo unten > "$far/Bilder und Töne/tief/unten.txt"
host=$(python3 -c 'import socket; print(socket.gethostbyname(socket.gethostname()))'); at="ana@$host:2222$far"
mkdir -p "$HOME/here/kiste"; echo local > "$HOME/here/kiste/lokal.txt"; ln -s lokal.txt "$HOME/here/kiste/zeiger.txt"; chmod 750 "$HOME/here/kiste"

"$BIN/bloody-files" "$HOME/here" & p=$!; sleep 1.5; keys 102 w100 +29 46 -29 w300; sees "1 item copied"
# An unknown server is only used after a question; turning back there joins nothing.
press "Connect to a server"; sees "entry 'Address'"; $PROBE type "sftp://$at"; sleep 0.3; shot servers-join; keys w100 28 w900
sees "Log In Anyway"; shot servers-key; python3 tests/a11y.py $app > "$out/servers-key-tree.txt" || fail "the question's accessibility tree"
keys 28 w600; [ ! -s "$HOME/.ssh/known_hosts" ] || fail "Cancel accepted the server's key"
press "Connect to a server"; $PROBE type "sftp://$at"; keys w100 28; sees "Log In Anyway"; press "Log In Anyway"; sees "password text 'Password'"
# A wrong password is asked for again, then the right one opens the folder.
sleep 0.3; $PROBE type nonsense; keys w100 28 w2500; sees "password text 'Password'"; shot servers-password; $PROBE type secret; keys w100 28
sees "eins.txt, 4 bytes"; sees "Bilder und Töne"; sleep 0.3; shot servers-folder; python3 tests/a11y.py $app > "$out/servers-tree.txt" || fail "accessibility tree"
grep -F "servers = [\"sftp://$(echo "$at" | sed 's|^ana@||; s|^|ana@|')\"]" "$XDG_CONFIG_HOME/bloody-de/settings.toml" > /dev/null || fail "the server was not remembered: $(cat "$XDG_CONFIG_HOME/bloody-de/settings.toml")"
grep -rl secret "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" && fail "the password was written down"
# Copying there, where links and permissions cannot be kept, a new folder, and copying back.
keys +29 47 -29 w1500; [ "$(cat "$far/kiste/lokal.txt" "$far/kiste/zeiger.txt")" = "$(printf 'local\nlocal')" ] && [ ! -e "$far/.bloody-copy.part" ] || fail "copying to the server: $(find "$far")"
keys +29 +42 49 -42 -29 w400; $PROBE type 'Neu'; keys 28 w900; [ -d "$far/New folderNeu" ] || fail "no new folder: $(ls "$far")"
$PROBE type 'zwei'; keys w100 +29 46 -29 w300 +29 38 -29 w300 +29 30 -29; $PROBE type "$HOME/here"; keys w100 28 w600 +29 47 -29 w1000; [ "$(cat "$HOME/here/zwei.txt")" = two ] || fail "copying from the server: $(ls "$HOME/here")"
# A server that stops answering holds up its own folder and nothing else.
pkill -STOP -f 'sshd-session|sshd: ana'; keys +56 105 -56 w500; sees "Loading"; press Home; sees "here, "; shot servers-stuck; pkill -CONT -f 'sshd-session|sshd: ana'
keys +56 105 -56; sees "zwei.txt, 4 bytes"
# Leaving takes its folder away, and us home.
eject=$(python3 tests/a11y.py $app | sed -n "s/.*button '\(Eject [^']*\)'.*/\1/p" | head -1); press "$eject"; sees "is disconnected"; sees "here, "
[ -z "$(ls "$XDG_RUNTIME_DIR/gvfs")" ] || fail "the server is still there"
# The drive: a wrong passphrase says so, the right one opens it.
press Reisefotos; sees "Enter a passphrase"; shot servers-drive; $PROBE type falsch; keys w100 28; sees "wrong passphrase"
press Reisefotos; sees "Enter a passphrase"; sleep 0.3; $PROBE type schlüssel; keys w100 28; sees "strand.txt, 6 bytes"
press "Eject Reisefotos"; sees "Reisefotos can be unplugged now"; sees "here, "; shot servers-ejected; grep -Fx "eject d1" "$work/calls" > /dev/null || fail "the drive was not ejected"
# Servers that announce themselves: they come and go, and odd names do no harm.
press Network; sees "No server in the local network"
near() { printf '[%s["Werkstatt","_sftp-ssh._tcp","nowhere.invalid","%s",2222,["path=%s","u=ana"]],["Büro","_smb._tcp","buero.local","10.0.0.9",445,[]]]' "${1:-}" "$host" "$far" > "$sys/near.new"; mv "$sys/near.new" "$sys/near"; }
near '["<b>x\u202e\nfile","_ftp._tcp","-evil/@x","10.0.0.8",21,[]],'; sees "Werkstatt, SFTP"; sees "Büro, SMB"; sees "<b>x  file, FTP"; shot servers-near; python3 tests/a11y.py $app > "$out/servers-near-tree.txt" || fail "the network's accessibility tree"
near; sleep 0.6; python3 tests/a11y.py $app | grep -F "<b>x" > /dev/null && fail "a server that left is still listed"
press "Büro, SMB"; sees "name the shared folder too"; keys 1 w300
press "Werkstatt, SFTP"; sees "password text 'Password'"; sleep 0.3; $PROBE type secret; keys w100 28; sees "eins.txt, 4 bytes"
keys +56 105 -56; sees "Werkstatt, SFTP"; touch "$sys/avahi-off"; sees "here, "; sleep 0.3; python3 tests/a11y.py $app | grep "button 'Network'" > /dev/null && fail "the network is shown without Avahi"
# Addresses that are none, and a saved server that is forgotten.
press "Connect to a server"; $PROBE type "smb://nas"; keys w100 28; sees "name the shared folder too"; keys +29 30 -29; $PROBE type "nonsense"; keys w100 28; sees "not the address of a server"
press "Forget sftp://$at"; grep -F 'servers = []' "$XDG_CONFIG_HOME/bloody-de/settings.toml" > /dev/null || fail "the server was not forgotten"
kill $p $drives $sshd $mock
[ $code = 0 ] && echo "ok: servers"
exit $code
