#!/bin/sh
# Opens each program under tests/headless.sh, uses it, and takes pictures. BIN holds the programs.
# LOOK=1 with UI_LANG, MODE, ACCENT and TAG only takes pictures.
set -u
export XDG_CONFIG_HOME=$(mktemp -d) XDG_DATA_HOME=$(mktemp -d) HOME=$(mktemp -d)
out=${LOGS:-/tmp}; tag=${TAG:-}; code=0
mkdir -p "$XDG_CONFIG_HOME/bloody-de"
printf '[region]\nlanguage = "%s"\n[appearance]\nmode = "%s"\naccent = "%s"\n' "${UI_LANG:-en}" "${MODE:-dark}" "${ACCENT:-#3584e4}" > "$XDG_CONFIG_HOME/bloody-de/settings.toml"
settings=$XDG_CONFIG_HOME/bloody-de/settings.toml
fail() { echo "FAIL: $*"; code=1; }
tree() { python3 tests/a11y.py "$1" > "$out/$1-tree$tag.txt" || fail "$1 accessibility tree"; }
has() { python3 tests/a11y.py "$1" | grep -F -- "$2" > /dev/null || fail "$1 does not show $2"; }
shot() { grim "$out/$1$tag.png"; }
keys() { $PROBE keys "$@"; }

calc() {
    "$BIN/bloody-calc" & p=$!; sleep 1.5
    $PROBE type '12+30%*2'; keys w100 28 w200
    $PROBE type '1/3'; sleep 0.4; shot calc
    [ -n "${LOOK:-}" ] || { has bloody-calc "12+30%*2 = 12.6"; has bloody-calc "= 0.3333333333333333333333333333"; tree bloody-calc; }
    printf '[calculator]\nscientific = true\n' >> "$settings"; kill $p; wait $p 2>/dev/null
    "$BIN/bloody-calc" & p=$!; sleep 1.5
    $PROBE type 'sqrt(2)*sin(30)'; keys w100 28 w300 57; $PROBE type '/0'; keys w100 28 w300; shot calc-science
    [ -n "${LOOK:-}" ] || has bloody-calc "Division by zero"
    kill $p
}

view() {
    dir=$HOME/pics; mkdir -p "$dir"
    python3 - "$dir" <<'PY'
import struct, sys, zlib
def png(path, w, h, px):
    rows = b"".join(b"\0" + b"".join(bytes(px(x, y)) for x in range(w)) for y in range(h))
    part = lambda k, d: struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress(rows)) + part(b"IEND", b""))
png(sys.argv[1] + "/a.png", 1200, 900, lambda x, y: (x * 255 // 1200, y * 255 // 900, 255 if (x // 100 + y // 100) % 2 else 90))
open(sys.argv[1] + "/c broken.png", "wb").write(b"\x89PNG not really")
PY
    "$BIN/bloody-view" "$dir/a.png" & p=$!; sleep 1.5; shot view
    [ -n "${LOOK:-}" ] && { kill $p; return; }
    has bloody-view "1 of 2"; has bloody-view "1200 × 900"; tree bloody-view
    # A large sideways photo: the picture is turned upright using the camera's note.
    $PROBE photo "$HOME/shot.jpg" 5120 2880
    python3 - "$HOME/shot.jpg" "$dir/b.jpg" <<'PY'
import sys
j = open(sys.argv[1], "rb").read()
t = b"II*\0\x08\0\0\0\x01\0\x12\x01\x03\0\x01\0\0\0\x06\0\0\0\0\0\0\0"
open(sys.argv[2], "wb").write(j[:2] + b"\xff\xe1" + (len(t) + 8).to_bytes(2, "big") + b"Exif\0\0" + t + j[2:])
PY
    kill $p; wait $p 2>/dev/null
    # Stands in for the CUPS program, which keeps its own copy of what it prints.
    mkdir -p "$HOME/bin"; printf '#!/bin/sh\nfor f; do :; done; cp "$f" "$HOME/printed.png"\n' > "$HOME/bin/lp"; chmod +x "$HOME/bin/lp"
    PATH="$HOME/bin:$PATH" "$BIN/bloody-view" "$dir" & p=$!; sleep 1.5
    s=$(date +%s%N); keys 106; for i in $(seq 40); do python3 tests/a11y.py bloody-view | grep "2 of 3" > /dev/null && break; sleep 0.1; done
    echo "opening a $(stat -c %s "$dir/b.jpg")-byte photo took $((($(date +%s%N) - s) / 1000000)) ms"; sleep 0.5; shot view-turned
    has bloody-view "2880 × 5120"
    keys 106 w400; has bloody-view "cannot be opened"
    keys 106 w400; has bloody-view "1 of 3"
    # Zoom with the keyboard, then turn.
    keys 103 w100 103 w100 103 w300; shot view-zoomed
    keys +29 19 -29 w500; has bloody-view "900 × 1200"
    keys +29 25 -29 w900; has bloody-view "Sent to the printer"
    [ "$(od -An -tu1 -j18 -N2 "$HOME/printed.png" | tr -s ' ')" = " 3 132" ] || fail "the turned picture was not printed 900 pixels wide"
    [ -z "$(find "$XDG_RUNTIME_DIR" -name 'bloody-print*')" ] || fail "the printed copy was left behind"
    # Dragging moves an enlarged picture; a double click fits it again.
    keys +29 2 -29 w400; shot view-a; $PROBE pointer 1280x720 +640,400 w50 -540,340 w300; shot view-b
    cmp -s "$out/view-a$tag.png" "$out/view-b$tag.png" && fail "dragging did not move the picture"
    has bloody-view 100%; $PROBE pointer 1280x720 640,400 w60 640,400 w400; python3 tests/a11y.py bloody-view | grep "100%" > /dev/null && fail "a double click did not fit the picture"
    keys 87 w600; shot view-full; keys 1 w500
    keys 111 w600; has bloody-view "Moved to Trash: a.png"; [ -f "$XDG_DATA_HOME/Trash/files/a.png" ] || fail "a.png is not in the trash"
    kill $p
}

for app in ${APPS:-calc view}; do $app; done
[ $code = 0 ] && echo "ok: apps"
exit $code
