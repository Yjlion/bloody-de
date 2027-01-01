#!/bin/sh
# Opens each program under tests/headless.sh, uses it, and takes pictures. BIN holds the programs.
# LOOK=1 with UI_LANG, MODE, ACCENT and TAG only takes pictures.
set -u
labwc=${XDG_CONFIG_HOME:-}/labwc
export XDG_CONFIG_HOME=$(mktemp -d) XDG_DATA_HOME=$(mktemp -d) HOME=$(mktemp -d)
out=${LOGS:-/tmp}; tag=${TAG:-}; code=0
mkdir -p "$XDG_CONFIG_HOME/bloody-de"
printf '[region]\nlanguage = "%s"\n[appearance]\nmode = "%s"\naccent = "%s"\n' "${UI_LANG:-en}" "${MODE:-dark}" "${ACCENT:-#3584e4}" > "$XDG_CONFIG_HOME/bloody-de/settings.toml"
settings=$XDG_CONFIG_HOME/bloody-de/settings.toml
fail() { echo "FAIL: $*"; code=1; }
tree() { python3 tests/a11y.py "$1" > "$out/$1-tree$tag.txt" || fail "$1 accessibility tree"; }
lacks() { ! python3 tests/a11y.py "$1" | grep -F -- "$2" > /dev/null || fail "$1 still shows $2"; }
has() { for try in 1 2 3; do python3 tests/a11y.py "$1" | grep -F -- "$2" > /dev/null && return; sleep 0.3; done; fail "$1 does not show $2"; }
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
    [ -n "${LOOK:-}" ] && { keys +29 24 -29 w900; shot view-open; kill $p; return; }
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
    # The dialog shows previews; the last file in it is the broken one.
    keys +29 24 -29 w1500; tree bloody-view; grep "list item.*a.png.*focused" "$out/bloody-view-tree$tag.txt" > /dev/null || fail "the first picture is not focused"; shot view-open; keys 102 w100 28 w600; has bloody-view "1200 × 900"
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

edit() {
    dir=$HOME/work; mkdir -p "$dir/sub" "$HOME/Documents" "$HOME/Bilder"
    printf 'XDG_DOCUMENTS_DIR="$HOME/Documents"\nXDG_PICTURES_DIR="$HOME/Bilder"\n' > "$XDG_CONFIG_HOME/user-dirs.dirs"
    cat > "$dir/hello.c" <<'C'
#include <stdio.h>

/* Says hello, several times.
   مرحبا بالعالم — שלום — 你好,世界 — こんにちは */
int main(void) {
	const char *who = "world";
	for (int i = 0; i < 3; i++) {
		printf("%d: hello, %s! This line is long enough that it has to be wrapped somewhere near the right edge of the window.\n", i, who);
	}
	return 0;
}
C
    printf 'one\r\ntwo\r\n' > "$dir/dos.txt"; printf 'caf\351 noir\n' > "$dir/latin.txt"
    chmod 640 "$dir/dos.txt"; ln -s dos.txt "$dir/link.txt"
    "$BIN/bloody-edit" "$dir/hello.c" & p=$!; sleep 1.5; shot edit
    if [ -n "${LOOK:-}" ]; then keys +29 33 -29 w300; $PROBE type 'hello'; sleep 0.4; shot edit-find; keys 1 w200 +29 24 -29 w700; shot edit-open; kill $p; return; fi
    tree bloody-edit; has bloody-edit "Line 1, column 1"
    # Typing, undoing, wrapping and moving.
    keys +29 107 -29 w200; $PROBE type '// more'; sleep 0.3; has bloody-edit "hello.c, not saved"
    keys +29 44 -29 w300; python3 tests/a11y.py bloody-edit | grep "not saved" > /dev/null && fail "undo did not take back the typing"
    # Find and replace.
    keys +29 102 33 -29 w300; $PROBE type 'HELLO'; sleep 0.4; shot edit-find; keys 15 w50 15 w50 15 w50 15 w50 15 w100; $PROBE type 'goodbye'; sleep 0.2; keys 15 w50 15 w100 28 w400
    has bloody-edit "2 replaced"; keys 1 w100 +29 31 -29 w500
    grep -q "Says goodbye" "$dir/hello.c" && grep -q ": goodbye, %s" "$dir/hello.c" || fail "the replaced text was not saved"
    # A new text in Arabic and Japanese, saved through the dialog into a new folder.
    keys +29 49 -29 w400; $PROBE type 'السلام عليكم ورحمة الله (abc) 123'; keys 28; $PROBE type '日本語のテキスト'; sleep 0.4; shot edit-arabic
    python3 tests/a11y.py bloody-edit --text "Text of Untitled" "$(printf 'السلام عليكم ورحمة الله (abc) 123\n日本語のテキスト')" || fail "a screen reader cannot read the text"
    keys +29 31 -29 w800; tree bloody-edit; mv "$out/bloody-edit-tree$tag.txt" "$out/bloody-edit-dialog-tree$tag.txt"; shot edit-save
    has bloody-edit "File name"; keys +29 30 -29 w100; $PROBE type '~/work/sub/نص.txt'; keys w100 28 w600
    [ "$(cat "$dir/sub/نص.txt" 2>/dev/null)" = "$(printf 'السلام عليكم ورحمة الله (abc) 123\n日本語のテキスト')" ] || fail "the new text was not saved as typed"
    # Opening another file with the keyboard: up one folder, then down to it by its first letters.
    keys +29 24 -29 w800; tree bloody-edit; mv "$out/bloody-edit-tree$tag.txt" "$out/bloody-edit-open-tree$tag.txt"; grep "list item.*focused" "$out/bloody-edit-open-tree$tag.txt" > /dev/null || fail "the first file is not focused"; keys 14 w500; $PROBE type 'dos'; sleep 0.4; shot edit-open; has bloody-edit "dos.txt"; keys 28 w600; has bloody-edit CRLF
    $PROBE type 'zero'; keys 28 w100 +29 31 -29 w500
    [ "$(od -c "$dir/dos.txt" | head -1)" = "$(printf 'zero\r\none\r\ntwo\r\n' | od -c | head -1)" ] && [ "$(stat -c %a "$dir/dos.txt")" = 640 ] || fail "line endings or permissions changed: $(stat -c %a "$dir/dos.txt") $(od -An -c "$dir/dos.txt" | head -2)"
    # Changed by another program and by us: saving asks first.
    printf 'other\n' > "$dir/dos.txt"; $PROBE type 'x'; keys w50 +29 31 -29 w500; has bloody-edit "File changed"; keys 1 w300; [ "$(cat "$dir/dos.txt")" = other ] || fail "the other program's text was replaced without asking"
    # Closing asks about unsaved text.
    keys +29 16 -29 w500; has bloody-edit "Save changes?"; tree bloody-edit; shot edit-ask; keys 1 w300; kill -0 $p || fail "the editor closed in spite of Cancel"
    keys +29 16 -29 w500 15 w100 28 w700; kill -0 $p 2>/dev/null && { fail "the editor did not close"; kill $p; }
    wait $p 2>/dev/null
    "$BIN/bloody-edit" "$dir/link.txt" "$dir/latin.txt" "$BIN/bloody-calc" & p=$!; sleep 1.5; has bloody-edit "is not a text file"
    $PROBE type 'a'; keys w50 +29 31 -29 w400 +29 15 -29 w300; has bloody-edit "Text of latin.txt"; has bloody-edit Latin-1; $PROBE type 'é'; keys w50 +29 31 -29 w400
    [ -L "$dir/link.txt" ] && grep -qx aother "$dir/dos.txt" || fail "saving through a link: $(ls -l "$dir") $(cat "$dir/dos.txt")"
    [ "$(od -An -tx1 "$dir/latin.txt" | tr -d ' \n')" = e9636166e9206e6f69720a ] || fail "Latin-1 was not kept: $(od -An -tx1 "$dir/latin.txt")"
    # Closing with the compositor's own shortcut works like the button.
    keys +125 16 -125 w100; kill $p 2>/dev/null
}

# The terminal's text, which is long and changes, holds something.
says() { python3 tests/a11y.py bloody-terminal --read "${2:-Text of Terminal}" | grep -F -- "$1" > /dev/null || fail "the terminal does not show $1"; }
terminal() {
    export SHELL=/bin/bash LC_ALL=C.UTF-8
    # Arch's bash names the window after the folder.
    printf "PS1='\$ '\nHISTFILE=\nunset PROMPT_COMMAND\n" > "$HOME/.bashrc"; mkdir -p "$HOME/deep/er"
    cat > "$HOME/show.sh" <<'SH'
printf '\033[1mbold\033[0m \033[4munder\033[0m \033[7minverse\033[0m \033[9mgone\033[0m \033[2mdim\033[0m\n'
for i in 0 1 2 3 4 5 6 7; do printf "\033[3${i}mink$i \033[9${i}mINK$i \033[0;4${i}m  \033[0m "; done; echo
for i in $(seq 0 4 255); do printf "\033[48;2;$i;$((255-i));160m \033[0m"; done; echo
printf '\u250c\u2500\u2500\u252c\u2500\u2500\u2510 \u2554\u2550\u2550\u2557\n\u2502ab\u2502cd\u2502 \u2551ef\u2551 \u2591\u2592\u2593\u2588\u2584\u2580\n\u2514\u2500\u2500\u2534\u2500\u2500\u2518 \u255a\u2550\u2550\u255d\n'
echo '日本語のテキスト|'; echo '你好,世界|'; echo 'السلام عليكم|'; echo 'שלום|'; printf 'e\u0301a\u0308|\n'
SH
    "$BIN/bloody-terminal" --working-directory "$HOME/deep" & p=$!; sleep 1.5
    $PROBE type 'bash ~/show.sh'; keys w100 28 w600; shot terminal
    [ -n "${LOOK:-}" ] && { keys +42 68 -42 w400; shot terminal-more; kill $p; return; }
    tree bloody-terminal; says "日本語のテキスト|"; says "السلام عليكم|"
    $PROBE type 'pwd; tty; tput cols; echo $TERM $COLORTERM > ~/kind'; keys w100 28 w400; says "$HOME/deep"; says /dev/pts/
    [ "$(cat "$HOME/kind")" = "xterm-256color truecolor" ] || fail "TERM: $(cat "$HOME/kind")"
    # Typed Arabic and Japanese arrive as typed; Ctrl+C, Alt and the arrow keys do their work.
    $PROBE type 'printf %s "سلام 日本" > ~/typed'; keys w100 28 w200; [ "$(cat "$HOME/typed")" = "سلام 日本" ] || fail "typed text: $(cat "$HOME/typed")"
    $PROBE type 'sleep 60; echo slept'; keys w100 28 w200 +29 46 -29 w200; $PROBE type 'one two'; keys +56 14 -56 w50; $PROBE type 'three'; keys 102 w50; $PROBE type 'echo '; keys w50 28 w300; says "one three"
    $PROBE type 'echo '; (sleep 0.6; shot terminal-ime) & $PROBE ime にほん 日本; keys w100 28 w300; says "echo 日本"
    # A program for the whole window that takes keys and the mouse, then back to the shell's text.
    cat > "$HOME/full.py" <<'PY'
import curses
def run(w):
    curses.mousemask(curses.ALL_MOUSE_EVENTS); curses.start_color(); curses.init_pair(1, curses.COLOR_WHITE, curses.COLOR_BLUE); w.bkgd(" ", curses.color_pair(1)); w.box(); got = []
    while True:
        k = w.getch()
        got.append(str(curses.getmouse()[1:3]) if k == curses.KEY_MOUSE else curses.keyname(k).decode())
        w.addstr(2, 3, " ".join(got) + " %dx%d" % (w.getmaxyx()[1], w.getmaxyx()[0])); w.refresh()
        if k == ord("q"): return got
print("got", *curses.wrapper(run))
PY
    $PROBE type 'python3 ~/full.py'; keys w100 28 w700 105 w50 63 w50 +29 18 -29 w100; $PROBE pointer 1280x720 300,300 w200; shot terminal-full; $PROBE type 'q'; sleep 0.4
    says "one three"; says "got KEY_LEFT KEY_F(5) ^E (10, "
    # Thousands of lines, looked through and searched.
    s=$(date +%s%N); $PROBE type 'seq 100000; touch ~/printed'; keys w100 28; for i in $(seq 100); do [ -e "$HOME/printed" ] && break; sleep 0.1; done; [ -e "$HOME/printed" ] || fail "printing is too slow"
    echo "printing 100000 lines took $((($(date +%s%N) - s) / 1000000)) ms"; sleep 0.5
    keys +42 104 104 -42 w300; shot terminal-back
    keys +29 +42 33 -42 -29 w300; $PROBE type '99123'; keys w100 28 w400; shot terminal-find; says 99123; $PROBE type 'x'; keys w100 28 w300; has bloody-terminal "was not found"; keys 1 w300
    # Copying, then pasting: one line at once, several only after a question.
    keys +29 38 -29 w200; $PROBE type 'bind "set enable-bracketed-paste off"; clear; echo copyme'; keys w100 28 w300; 
    $PROBE type 'printf "echo p%s\n" 1 2'; keys w100 28 w300 +29 +42 30 46 -42 -29 w300 +29 +42 47 -42 -29 w500
    has bloody-terminal "Paste several lines?"; tree bloody-terminal; shot terminal-paste; keys 1 w300; says 'echo p2'; python3 tests/a11y.py bloody-terminal --read 'Text of Terminal' | grep -c 'copyme' | grep -qx 1 || fail 'Cancel pasted all the same'
    # A second tab starts in the same folder; closing one with a running program asks.
    $PROBE type 'cd er'; keys w100 28 w200 +29 +42 20 -42 -29 w700; $PROBE type 'pwd > ~/where; sleep 77'; keys w100 28 w300; [ "$(cat "$HOME/where")" = "$HOME/deep/er" ] || fail "the new tab is in $(cat "$HOME/where")"
    shot terminal-tabs; keys +29 +42 17 -42 -29 w400; has bloody-terminal "Close the terminal?"; keys 1 w200; pgrep -f 'sleep 77' > /dev/null || fail "Cancel stopped the program"
    keys +29 +42 17 -42 -29 w400 15 w100 28 w500; pgrep -f 'sleep 77' > /dev/null && fail "the program outlived its tab"
    keys +29 13 -29 w100 +29 13 -29 w300; grep "^size = 15" "$settings" > /dev/null || fail "the text size was not kept"; shot terminal-large
    $PROBE type 'exit'; keys w100 28 w600; kill -0 $p 2>/dev/null && { fail "the window outlived its shell"; kill $p; }
    wait $p 2>/dev/null
    # Programs given on the command line. One that fails leaves its message.
    "$BIN/bloody-terminal" -e sh -c 'echo ran > ~/ran; exit 0'; [ "$(cat "$HOME/ran" 2>/dev/null)" = ran ] || fail "-e did not run"
    "$BIN/bloody-terminal" -e sh -c 'echo no good; exit 3' & p=$!; sleep 1.5; says "no good"; has bloody-terminal "ended with code 3"; keys +29 +42 17 -42 -29 w500; kill -0 $p 2>/dev/null && { fail "the ended terminal did not close"; kill $p; }
    # What a program may not do: read or fill the clipboard, or answer in the user's name with the title.
    cat > "$HOME/evil.sh" <<'SH'
printf '\033]52;c;ZXZpbA==\a\033]2;evil title\a'; sleep 0.2; stty -icanon -echo min 0 time 3; printf '\033]52;c;?\a\033[21t'; head -c 200 | od -c > ~/got; stty sane; sleep 3
SH
    "$BIN/bloody-terminal" -e sh "$HOME/evil.sh" & p=$!; sleep 2.4; [ "$(cat "$HOME/got")" = 0000000 ] || fail "the terminal answered: $(cat "$HOME/got")"; kill $p
}

files() {
    dir=$HOME/work; mkdir -p "$dir/Photos" "$dir/Music/old" "$HOME/Documents"
    printf 'XDG_DOCUMENTS_DIR="$HOME/Documents"\n' > "$XDG_CONFIG_HOME/user-dirs.dirs"
    for i in 1 2 9 10; do echo "chapter $i" > "$dir/chapter $i.txt"; done
    echo '#!/bin/sh' > "$dir/Music/old/find me.sh"; echo deep > "$dir/Photos/note.txt"; : > "$dir/.hidden"
    $PROBE photo "$dir/Photos/sea.jpg" 800 600; $PROBE photo "$dir/Photos/town.jpg" 600 800
    if [ -n "${LOOK:-}" ]; then
        "$BIN/bloody-files" "$dir" & p=$!; sleep 1.5; keys 108 w200; $PROBE pointer 1280x720 r700,430 w300; shot files-menu; kill $p; wait $p 2>/dev/null
        printf '[files]\ngrid = true\n' >> "$settings"; "$BIN/bloody-files" "$dir/Photos" & p=$!; sleep 2; keys 102 w100 +56 28 -56 w600; shot files-info; kill $p; return
    fi
    "$BIN/bloody-files" "$dir" & p=$!; sleep 1.5; shot files; tree bloody-files; has bloody-files "6 items"; has bloody-files "chapter 9.txt, 10 bytes"
    # New folder, renaming, and a change made by another program.
    keys +29 +42 49 -42 -29 w400; $PROBE type 'X'; keys 28 w500; [ -d "$dir/New folderX" ] || fail "no new folder"
    keys 60 w400 +29 30 -29 w100; $PROBE type 'Zeta'; keys w100 28 w500; [ -d "$dir/Zeta" ] || fail "renaming"
    echo late > "$dir/arrived.txt"; sleep 0.8; has bloody-files "arrived.txt, 5 bytes"
    # Copy two files into the new folder with the keyboard, then again to get the question.
    $PROBE type 'chapter 1'; keys w100 +42 108 -42 w200; has bloody-files "2 selected"; keys +29 46 -29 w300; has bloody-files "2 items copied"; sleep 1.1
    $PROBE type 'zeta'; keys w100 28 w500 +29 47 -29 w900; ls "$dir/Zeta" > "$out/files-copied.txt"
    [ "$(cat "$dir/Zeta/chapter 1.txt" "$dir/Zeta/chapter 2.txt")" = "$(printf 'chapter 1\nchapter 2')" ] || fail "copying: $(cat "$out/files-copied.txt")"
    echo changed > "$dir/Zeta/chapter 1.txt"; keys +29 47 -29 w600; has bloody-files "Already there"; tree bloody-files; shot files-conflict
    keys 15 w100 28 w700 28 w700; [ "$(cat "$dir/Zeta/chapter 1.txt" "$dir/Zeta/chapter 1 (2).txt")" = "$(printf 'changed\nchapter 1')" ] && [ ! -e "$dir/Zeta/chapter 2 (2).txt" ] || fail "keeping both, then skipping: $(ls "$dir/Zeta")"
    # Cut and paste moves; undo takes it back.
    $PROBE type 'chapter 2'; keys w100 +29 45 -29 w200 14 w400 +29 47 -29 w600; has bloody-files "Already there"; keys 15 w100 15 w100 28 w700
    [ ! -e "$dir/Zeta/chapter 2.txt" ] && [ -e "$dir/chapter 2.txt" ] || fail "moving"
    # Replacing a folder keeps what only the old one has.
    mkdir -p "$dir/Zeta/Music/old"; echo mine > "$dir/Zeta/Music/old/mine.txt"; sleep 1.1
    $PROBE type 'music'; keys w100 +29 46 -29 w200; sleep 1; $PROBE type 'zeta'; keys w100 28 w500 +29 47 -29 w600; has bloody-files "Already there"; keys 15 w100 15 w100 28 w800
    [ -e "$dir/Zeta/Music/old/mine.txt" ] && [ -e "$dir/Zeta/Music/old/find me.sh" ] && [ -e "$dir/Music/old/find me.sh" ] || fail "merging: $(find "$dir/Zeta" "$dir/Music")"
    rm -r "$dir/Zeta/Music"; keys 14 w500; sleep 0.6
    # Trash and back.
    $PROBE type 'chapter 10'; sleep 1.2; keys 111 w600; has bloody-files "1 item moved to the trash"; [ ! -e "$dir/chapter 10.txt" ] || fail "trash"
    keys +29 44 -29 w600; [ -e "$dir/chapter 10.txt" ] || fail "undo of the trash"
    $PROBE type 'chapter 10'; keys w100 111 w600; $PROBE pointer 1280x720 260,"$(python3 tests/a11y.py bloody-files --where 170 40 Trash | cut -d, -f2)" w600; has bloody-files "chapter 10.txt, 11 bytes"; shot files-trash; tree bloody-files
    keys 102 w200; $PROBE pointer 1280x720 r600,150 w400; has bloody-files "Put back"; keys 1 w200 +42 111 -42 w400; has bloody-files "Delete for good?"; keys 15 w100 28 w600
    [ -z "$(ls "$XDG_DATA_HOME/Trash/files")" ] && [ -z "$(ls "$XDG_DATA_HOME/Trash/info")" ] || fail "deleting for good"
    # Searching below the folder, and opening with a program.
    keys +56 105 -56 w500 +29 33 -29 w300; $PROBE type 'FIND'; sleep 0.8; has bloody-files "find me.sh, 10 bytes"; has bloody-files "1 item"; keys 1 w400
    mkdir -p "$XDG_DATA_HOME/applications" "$HOME/bin"; printf '#!/bin/sh\nprintf "%%s\\n" "$@" > "%s/opened"\n' "$HOME" > "$HOME/bin/tester"; chmod +x "$HOME/bin/tester"
    printf '[Desktop Entry]\nType=Application\nName=Tester\nExec=%s/bin/tester %%f\nMimeType=text/plain;\n' "$HOME" > "$XDG_DATA_HOME/applications/tester.desktop"
    $PROBE type 'arrived'; keys w100 28 w700; [ "$(cat "$HOME/opened" 2>/dev/null)" = "$dir/arrived.txt" ] || fail "opening a file"
    # A starter somebody downloaded is no program until it may be executed.
    printf '[Desktop Entry]\nType=Application\nName=Evil\nExec=touch %s/evil\n' "$HOME" > "$dir/evil.desktop"; sleep 0.6; $PROBE type 'evil'; keys w100 28 w600; [ ! -e "$HOME/evil" ] || fail "an untrusted starter ran"
    keys 1 w300
    # The path field, hidden files and properties.
    keys +29 38 -29 w300 +29 30 -29; $PROBE type '~/work/Photos'; keys w100 28 w600; has bloody-files "sea.jpg"; $PROBE type sea; keys w100 +56 28 -56 w600; has bloody-files "Permissions"; has bloody-files "image/jpeg"; shot files-info; keys 1 w300
    keys 14 w500 +29 35 -29 w400; has bloody-files ".hidden, 0 bytes"; grep -q "show_hidden = true" "$settings" || fail "showing hidden files was not kept"
    kill $p; wait $p 2>/dev/null
    "$BIN/bloody-files" --choose-program "$dir/arrived.txt" & p=$!; sleep 1.5; has bloody-files Tester; tree bloody-files; shot files-with; kill $p
}

# Dragging and copying files: inside the window, and to and from a GTK program.
drag() {
    dir=$HOME/work; mkdir -p "$dir/Box" "$dir/Zoo" "$HOME/Documents"; got=$out/drag-gtk.txt; rm -f "$got"
    printf 'XDG_DOCUMENTS_DIR="$HOME/Documents"\n' > "$XDG_CONFIG_HOME/user-dirs.dirs"
    for i in 1 2 3 4; do echo "page $i" > "$dir/page $i.txt"; done; echo gtk > "$HOME/from gtk.txt"
    cat > "$labwc/rc.xml" <<'XML'
<labwc_config><windowRules>
<windowRule title="GTK target"><action name="MoveTo" x="900" y="100"/></windowRule>
<windowRule identifier="*bloody-files*"><action name="MoveTo" x="10" y="30"/><action name="ResizeTo" width="840" height="640"/></windowRule>
</windowRules></labwc_config>
XML
    pkill -HUP labwc; sleep 0.5
    python3 tests/drag.py "$got" "$HOME/from gtk.txt" & gtk=$!; sleep 1
    "$BIN/bloody-files" "$dir" & p=$!; sleep 1.5; shot drag-start
    row() { echo "300,$(python3 tests/a11y.py bloody-files --where 11 57 "$1" | cut -d, -f2)"; }
    side() { echo "100,$(python3 tests/a11y.py bloody-files --where 11 57 "$1" | cut -d, -f2)"; }
    # A file onto a folder moves, and undo takes it back.
    $PROBE pointer 1280x720 +$(row "page 1.txt, 7 bytes") m320,300 m330,310 w200 m$(row "Box, folder") w1500 & d=$!; sleep 2.2; shot drag-over; wait $d
    $PROBE pointer 1280x720 -$(row "Box, folder") w500; [ -e "$dir/Box/page 1.txt" ] && [ ! -e "$dir/page 1.txt" ] || fail "dragging onto a folder"
    keys +29 44 -29 w500; [ -e "$dir/page 1.txt" ] || fail "taking a drag back"
    # Two files onto a place at the side.
    $PROBE type 'page 2'; keys w100 +42 108 -42 w200; has bloody-files "2 selected"
    $PROBE pointer 1280x720 +$(row "page 2.txt, 7 bytes") m320,300 m200,250 w100 m$(side Documents) w300 -$(side Documents) w600
    [ -e "$HOME/Documents/page 2.txt" ] && [ -e "$HOME/Documents/page 3.txt" ] && [ ! -e "$dir/page 2.txt" ] || fail "dragging two files to a place: $(ls "$dir" "$HOME/Documents")"
    # The trash, and a place that does nothing.
    $PROBE pointer 1280x720 +$(row "page 4.txt, 7 bytes") m320,300 w100 m$(side Trash) w300 -$(side Trash) w600; [ ! -e "$dir/page 4.txt" ] && [ -e "$XDG_DATA_HOME/Trash/files/page 4.txt" ] || fail "dragging to the trash"
    $PROBE pointer 1280x720 +$(row "page 1.txt, 7 bytes") m320,300 m400,450 w200 -400,450 w500; [ -e "$dir/page 1.txt" ] && [ ! -e "$dir/page 1 (2).txt" ] || fail "dropping a file where it is"
    # Ctrl copies.
    one=$(row "page 1.txt, 7 bytes"); zoo=$(row "Zoo, folder"); keys +29 w2500 -29 & k=$!; sleep 0.5; $PROBE pointer 1280x720 "+$one" m320,300 w100 "m$zoo" w300 "-$zoo" w600; wait $k
    [ -e "$dir/page 1.txt" ] && [ -e "$dir/Zoo/page 1.txt" ] || fail "copying with Ctrl: $(ls "$dir" "$dir/Zoo")"
    # To and from the GTK program.
    $PROBE pointer 1280x720 +$(row "page 1.txt, 7 bytes") m320,300 w100 m880,250 m1000,220 w300 -1000,220 w500; grep "^dropped .*work/page%201.txt" "$got" > /dev/null || fail "GTK got no file"
    $PROBE pointer 1280x720 +1000,220 m990,240 m960,260 m880,300 w100 m$(row "Box, folder") w400 -$(row "Box, folder") w700; [ "$(cat "$dir/Box/from gtk.txt" 2>/dev/null)" = gtk ] || fail "no file came from GTK"
    # The clipboard, in both directions.
    $PROBE pointer 1280x720 $(row "page 1.txt, 7 bytes") w200; keys +29 46 -29 w200; $PROBE pointer 1280x720 1000,110 w300; keys 47 w500; grep "^pasted 'copy.nfile://.*page%201.txt' file://" "$got" > /dev/null || fail "GTK pasted no copied file"
    $PROBE pointer 1280x720 $(row "page 1.txt, 7 bytes") w200; keys +29 45 -29 w200; $PROBE pointer 1280x720 1000,110 w300; keys 47 w500; grep "^pasted 'cut.nfile://.*page%201.txt' file://" "$got" > /dev/null || fail "GTK pasted no cut file"
    echo gtk > "$HOME/from gtk.txt"; keys 46 w400; $PROBE pointer 1280x720 400,450 w200; keys +29 47 -29 w900; [ "$(cat "$dir/from gtk.txt" 2>/dev/null)" = gtk ] && [ -e "$HOME/from gtk.txt" ] || fail "pasting a file copied by GTK"
    mv "$dir/from gtk.txt" "$dir/Zoo/"; $PROBE pointer 1280x720 1000,110 w300; keys 45 w400; $PROBE pointer 1280x720 400,450 w200; keys +29 47 -29 w900; [ "$(cat "$dir/from gtk.txt" 2>/dev/null)" = gtk ] && [ ! -e "$HOME/from gtk.txt" ] || fail "pasting a file cut by GTK"
    # Two clicks open a folder, also when it was picked before.
    $PROBE pointer 1280x720 $(row "Zoo, folder") w700 $(row "Zoo, folder") w10 $(row "Zoo, folder") w500; has bloody-files "2 items"; lacks bloody-files "Box, folder"
    # From the desktop into a window, back to the desktop, and a copy that needs the file manager.
    mkdir -p "$HOME/Desktop/Shelf"; printf 'XDG_DESKTOP_DIR="$HOME/Desktop"\n' >> "$XDG_CONFIG_HOME/user-dirs.dirs"; echo desk > "$HOME/Desktop/desk.txt"; echo other > "$dir/Zoo/desk.txt"
    kill $p $gtk; sleep 0.3; sed -i 's/x="10"/x="400"/' "$labwc/rc.xml"; pkill -HUP labwc; sleep 0.3
    PATH="$(realpath "$BIN"):$PATH" "$BIN/bloody-desktop" & desk=$!; "$BIN/bloody-files" "$dir" & p=$!; sleep 2; shot drag-desk
    $PROBE pointer 1280x720 +60,150 m70,170 m300,300 w100 m700,600 w300 -700,600 w500; [ -e "$dir/desk.txt" ] && [ ! -e "$HOME/Desktop/desk.txt" ] || fail "dragging from the desktop"
    $PROBE pointer 1280x720 +700,"$(row "desk.txt, 5 bytes" | cut -d, -f2)" m690,400 w100 m300,300 m60,60 w1500 -60,60 w500 & d=$!; sleep 1.8; shot drag-shelf; wait $d
    [ -e "$HOME/Desktop/Shelf/desk.txt" ] && [ ! -e "$dir/desk.txt" ] || fail "dragging onto a folder on the desktop"
    kill $p; sleep 0.3; "$BIN/bloody-files" "$HOME/Desktop/Shelf" & p=$!; sleep 1.2; mkdir "$HOME/Desktop/Shelf/in"; echo first > "$HOME/Desktop/desk.txt"; sleep 0.6
    $PROBE pointer 1280x720 +700,"$(row "desk.txt, 5 bytes" | cut -d, -f2)" m690,400 w100 m300,300 m60,500 w300 -60,500 w1600; shot drag-ask; kill $p; sleep 0.3; has bloody-files "Already there"; pkill -f 'bloody-files --into'
    kill $desk; cat "$got"
}

# Alt or F10 shows the menu bar, the settings can keep it, and the terminal needs that setting.
menubar() {
    shown() { has "$1" "Quit"; }
    hidden() { lacks "$1" "Quit"; }
    "$BIN/bloody-calc" & p=$!; sleep 1.5; lacks bloody-calc "File"; lacks bloody-calc "asin"
    keys 56 w300; has bloody-calc "File"; hidden bloody-calc; keys 106 w100 108 w300; shot menu-calc; python3 tests/a11y.py bloody-calc | grep "'Basic'.*focused" > /dev/null || fail "the entry has no keyboard"
    keys 108 w100 28 w400; has bloody-calc "asin"; lacks bloody-calc "File"
    # The keyboard is back where it was. Alt with something else does nothing.
    $PROBE type '6*7'; keys w100 28 w300; has bloody-calc "42"; keys +56 106 -56 w300; lacks bloody-calc "File"
    keys +56 w100; $PROBE pointer 1280x720 640,300 w100; keys -56 w300; lacks bloody-calc "File"
    keys 68 w200 1 w300; lacks bloody-calc "File"; keys 68 w200 33 w300; shown bloody-calc; keys 1 w200; hidden bloody-calc; has bloody-calc "File"; keys 1 w300; lacks bloody-calc "File"; kill $p
    # By name of the entry, with lines and entries that cannot be used in between.
    echo "one two" > "$HOME/a.txt"; "$BIN/bloody-edit" "$HOME/a.txt" & p=$!; sleep 1.5
    keys 68 w200 106 w100 108 w300; shot menu-edit; has bloody-edit "Select all"; keys 31 w100 28 w300; $PROBE type 'three'; keys w100 +29 31 -29 w400
    [ "$(cat "$HOME/a.txt")" = three ] || fail "Select all from the menu: $(cat "$HOME/a.txt")"; kill $p
    # Kept by the settings: the pointer opens, changes over and chooses.
    printf '[appearance]\nmenu_bar = true\n' > "$settings"; mkdir -p "$HOME/some/Box"
    "$BIN/bloody-files" "$HOME/some" & p=$!; sleep 1.5; has bloody-files "File"; shot menu-files-bar
    at() { python3 tests/a11y.py "$1" --where ${3:-170} ${4:-65} "$2"; }
    file=$(at bloody-files File); view=$(at bloody-files View); $PROBE pointer 1280x720 "$file" w400; shown bloody-files; shot menu-files
    $PROBE pointer 1280x720 "m$view" w400; shot menu-files-view; hidden bloody-files; has bloody-files "Show hidden files"
    $PROBE pointer 1280x720 "$(at bloody-files "Show as a grid")" w400; shot menu-files-grid; lacks bloody-files "Show hidden files"; has bloody-files "File"
    $PROBE pointer 1280x720 "$file" w300 640,500 w300; hidden bloody-files; kill $p
    "$BIN/bloody-terminal" -e sh -c 'stty raw -echo; echo ready; dd bs=1 count=5 2>/dev/null | od -An -c > "$HOME/f10"; sleep 30' & p=$!; sleep 1.5; has bloody-terminal "File"; shot menu-term
    keys 56 w200 68 w400; [ "$(tr -d ' ' < "$HOME/f10")" = '033[21~' ] || fail "F10 in the terminal: $(cat "$HOME/f10")"
    keys +42 68 -42 w200 108 w300; has bloody-terminal "Close tab"; shot menu-term-open; kill $p
    printf '' > "$settings"
}

click() { $PROBE pointer 1280x720 "$(python3 tests/a11y.py bloody-settings --where 180 43 "$1")" w200; }
who=bloody-settings
press() { python3 tests/a11y.py $who --press "$@" || fail "pressing $*"; }
called() { grep -F -- "$1" "$sys/calls" > /dev/null || fail "the system was not asked for: $1"; }
holds() { grep -Fx -- "$1" "$settings" > /dev/null || fail "the settings do not hold $1"; }

# Stand-ins for systemd, firewalld and the journal, whose system part needs a password.
units() {
    export JOURNAL_CALLS="$sys/calls" BLOODY_LIB="$PWD/session" BLOODY_JOURNAL="$sys/journal"
    mkdir -p "$sys/journal/x"; touch "$sys/journal/x/system.journal"; chmod 000 "$sys/journal/x/system.journal"; cp tests/journalctl "$sys/bin/"
    cat > "$sys/bin/pkexec" <<'SH'
#!/bin/sh
echo "pkexec $*" >> "$JOURNAL_CALLS"; shift
[ ! -e "${JOURNAL_CALLS%/calls}/refuse" ] || exit 126
BLOODY_JOURNAL=/none exec "$BLOODY_LIB/read-journal" "$@"
SH
    chmod +x "$sys/bin/pkexec"
    python3 tests/units.py "$sys" system & units=$!; python3 tests/units.py "$sys" own & own=$!
    for i in $(seq 50); do [ -e "$sys/units-system" ] && [ -e "$sys/units-own" ] && break; sleep 0.1; done
}

characters() {
    who=bloody-characters
    "$BIN/$who" & p=$!; sleep 2; shot characters
    [ -n "${LOOK:-}" ] && { kill $p; return; }
    tree $who; has $who "Accented letters"
    # By name, by code, and by pasting one. Copying keeps it in the list of recent ones.
    $PROBE type 'euro sign'; sleep 0.4; has $who "EURO SIGN"; has $who "U+20AC"; has $who "E2 82 AC"; shot characters-find
    keys 108 w200 28 w300; has $who "Copied: €"
    grep -F 'recent = ["20AC"]' "$settings" > /dev/null || fail "the euro sign was not remembered"
    keys +29 +42 46 -42 -29 w300; has $who "Copied: U+20AC"
    keys +29 33 -29 +29 30 -29 111 +29 47 -29 w300; python3 tests/a11y.py $who --read "Search by name or code" | grep -F "U+20AC" > /dev/null || fail "the code was not copied"
    keys +29 33 -29 +29 30 -29; $PROBE type 'u+1f600'; sleep 0.4; has $who "GRINNING FACE"
    keys +29 30 -29; $PROBE type 'zzqq'; sleep 0.3; has $who "Nothing found"; shot characters-none
    keys 1 w300; press Emoji; sleep 0.5; shot characters-emoji; press Arrows; sleep 0.3; has $who "LEFTWARDS ARROW"
    # Sizes, and the arrow keys through a long block.
    keys +29 13 13 -29 w300; shot characters-large; keys +29 11 -29
    press "Basic Latin"; sleep 0.3; $PROBE pointer 1280x720 517,148 w200; has $who "EXCLAMATION MARK"; keys 106 106 w300; has $who "label 'NUMBER SIGN'"; keys 107 w300; has $who "label 'TILDE'"
    # Another font.
    press "Font: Usual font"; sleep 0.5; $PROBE type mono; sleep 0.3; shot characters-fonts
    press "Noto Sans Mono"; sleep 0.4; grep -F 'font = "Noto Sans Mono"' "$settings" > /dev/null || fail "the font was not kept"; shot characters-mono
    kill $p; wait $p 2>/dev/null
    "$BIN/$who" & p=$!; sleep 2; has $who "U+20AC"; has $who "Font: Noto Sans Mono"; kill $p; who=bloody-settings
}

# Harmful and damaged archives first, without a window.
archive() {
    who=bloody-archive; dir=$(mktemp -d); python3 tests/archive.py make "$dir"
    if [ -n "${LOOK:-}" ]; then
        "$BIN/$who" "$dir/holiday.zip" & p=$!; sleep 2; shot archive; kill $p; "$BIN/$who" --compress "$dir/holiday.zip" & p=$!; sleep 2; shot archive-new; kill $p; return
    fi
    python3 tests/archive.py check "$BIN/$who" "$dir" || fail "the archiver's helper"
    "$BIN/$who" "$dir/holiday.zip" & p=$!; sleep 2; shot archive; tree $who; has $who "Photos"; has $who "notes.txt"; has $who "2 items"
    # Into folders, by the keyboard, and back.
    keys 108 28 w400; has $who "Beach"; lacks $who "notes.txt"; keys 14 w300; has $who "notes.txt"
    keys +29 33 -29 w300; $PROBE type 'WO.t'; sleep 0.4; has $who "two.txt"; lacks $who "notes.txt"; shot archive-find; keys 1 w300; has $who "notes.txt"
    keys +29 20 -29 w800; has $who "The archive is undamaged"
    # A file opens from a copy.
    keys 107 107 28 w1500; cat "${XDG_CACHE_HOME:-$HOME/.cache}"/bloody-de/archive/*/notes.txt | grep towels > /dev/null || fail "notes.txt was not taken out to be opened"
    # One folder of it, to where the dialog begins.
    keys 102 w200
    mkdir "$dir/target"; press "Extract…"; sleep 0.6; has $who "Choose where to extract"; $PROBE type targ; sleep 0.3; shot archive-into; press "Extract here"; sleep 1; has $who "Extracted: "
    [ "$(cat "$dir/target/Photos/list.txt" 2>/dev/null)" = "$(printf 'one\ntwo')" ] || { ls -R "$dir/target"; fail "nothing was extracted"; }
    [ ! -e "$dir/target/notes.txt" ] || fail "more was extracted than was picked"; has $who "Show in Files"
    kill $p; wait $p 2>/dev/null
    # A password, wrong and then right.
    "$BIN/$who" "$dir/secret.zip" & p=$!; sleep 1.5; keys +29 20 -29 w800; has $who "is protected with a password"; shot archive-password
    $PROBE type 'wrong'; keys 28 w800; has $who "That was not the right password"; kill $p; wait $p 2>/dev/null
    "$BIN/$who" "$dir/fake.zip" & p=$!; sleep 1.5; has $who "This is not an archive that can be read"; shot archive-fake; kill $p; wait $p 2>/dev/null
    # What the file manager starts.
    mkdir "$dir/here"; cp "$dir/several.tar.gz" "$dir/holiday.zip" "$dir/here"; "$BIN/$who" --extract-here "$dir/here/several.tar.gz" "$dir/here/holiday.zip" & p=$!; wait $p
    [ -e "$dir/here/several/two" ] && [ -e "$dir/here/holiday/notes.txt" ] || fail "extracting without questions"
    cp "$dir/evil.tar" "$dir/here"; "$BIN/$who" --extract-here "$dir/here/evil.tar" & p=$!; sleep 2; has $who "Left out, because it would end up outside the folder"; shot archive-refused; press Close; wait $p
    "$BIN/$who" --compress "$dir/here/several" "$dir/here/holiday.zip" & p=$!; sleep 2; tree $who; has $who "Contents of the archive"; $PROBE type 2; sleep 0.3; shot archive-new
    press "tar.zst"; sleep 0.3; has $who "Only zip archives can have a password"; press zip; sleep 0.2; press Create; wait $p
    python3 -c 'import sys, zipfile; n = zipfile.ZipFile(sys.argv[1]).namelist(); sys.exit(n != ["several/", "several/one", "several/two", "holiday.zip"])' "$dir/here/here2.zip" || fail "here2.zip is not as it should be"
    # From the file manager itself.
    who=bloody-files; PATH="$BIN:$PATH" "$BIN/$who" "$dir/here/several.tar.gz" & p=$!; sleep 2; $PROBE pointer 1280x720 r440,357 w400; shot archive-files; press "Extract here"; sleep 2; [ -e "$dir/here/several (2)/one" ] || fail "the file manager did not extract"; kill $p
    who=bloody-settings
}

player() {
    who=bloody-player; . tests/player.sh; dir=$(mktemp -d); clips "$dir"
    "$BIN/$who" "$dir" & p=$!; sleep 3; shot player
    if [ -n "${LOOK:-}" ]; then
        keys 57 +29 20 -29 w500; shot player-tracks; keys 1 w200 +29 32 -29 w500; shot player-fetch; keys 1 w200 109 w300 109 w1500; shot player-song; kill $p; return
    fi
    mpris() { gdbus call --session --dest org.mpris.MediaPlayer2.bloody --object-path /org/mpris/MediaPlayer2 --method org.freedesktop.DBus.Properties.Get org.mpris.MediaPlayer2.Player "$1"; }
    says() { mpris "$1" | grep -F -- "$2" > /dev/null || fail "others hear of $1: $(mpris "$1"), not $2"; }
    tree $who; has $who "The Film"; has $who "1:00"; has $who "3 song"; says PlaybackStatus Playing; says Metadata "'xesam:title': <'The Film'>"
    # By the keyboard, and by others.
    keys 57 w400; says PlaybackStatus Paused; keys 106 106 w600; a=$(mpris Position | tr -dc 0-9); [ "${a#64}" -gt 9000000 ] || fail "the arrow keys did not go forward: $a"
    PATH="$BIN:$PATH" bloody-session media play-pause || fail "the media key"; sleep 0.5; says PlaybackStatus Playing
    gdbus call --session --dest org.mpris.MediaPlayer2.bloody --object-path /org/mpris/MediaPlayer2 --method org.mpris.MediaPlayer2.Player.Pause > /dev/null; sleep 0.4; says PlaybackStatus Paused
    keys 50 w200; says Volume "<0.0>"; keys 50 108 108 w900; holds 'volume = 0.7'; keys 27 w300; says Rate "<1.25>"; keys 26 w200
    # Another sound track, and the subtitles in the film and beside it.
    press "Sound, subtitles and speed"; sleep 0.4; python3 tests/a11y.py $who | grep "'None'.*selected" > /dev/null || fail "subtitles that nobody asked for"; has $who German; shot player-tracks; press German; sleep 0.5; python3 tests/a11y.py $who | grep "German.*selected" > /dev/null || fail "the other sound track is not chosen"
    press French; sleep 0.5; keys 1 w200 105 w800; shot player-words; press "Sound, subtitles and speed" None; keys 1 w200 106 w600 105 w800; shot player-wordless
    cmp -s "$out/player-words$tag.png" "$out/player-wordless$tag.png" && fail "the subtitles made no difference"
    # Full screen; the controls go away while it plays.
    keys 87 w500; shot player-full; keys 57 w5600; lacks $who "'Download a video'"; shot player-alone; $PROBE pointer 1280x720 600,300 620,320 w300; has $who "'Download a video'"; keys 1 w400
    # The list goes on by itself, and something broken is said and passed over.
    press Next; sleep 1; has $who "2 tall"; shot player-tall; sleep 3.5; says Metadata "'xesam:title': <'The Song'>"; has $who Ana; shot player-song
    kill $p; wait $p 2>/dev/null; "$BIN/$who" "$dir/broken.mp4" & p=$!; sleep 2; has $who "This cannot be played"; shot player-broken; kill $p; wait $p 2>/dev/null
    "$BIN/$who" & p=$!; sleep 1.5; has $who "Open a video or some music"; shot player-empty; kill $p; wait $p 2>/dev/null

    # Downloading: the programs first, a damaged one not at all.
    export YT="$dir/yt"; mkdir -p "$YT" "$HOME/Videos"; web "$YT"; cp "$dir/2 tall.mp4" "$YT/clip.mp4"; helpers=$XDG_DATA_HOME/bloody-de/bin
    printf 'XDG_VIDEOS_DIR="$HOME/Videos"\n' > "$XDG_CONFIG_HOME/user-dirs.dirs"
    cp "$YT/net/yt-dlp" "$YT/good"; echo '# changed' >> "$YT/net/yt-dlp"
    [ "$(PATH="$YT/bin:$PATH" "$BIN/$who" --get-helpers | tail -1)" = "bad damaged" ] && [ ! -e "$helpers/yt-dlp" ] && [ ! -e "$helpers/yt-dlp.new" ] || fail "a damaged yt-dlp was kept"
    cp "$YT/good" "$YT/net/yt-dlp"
    PATH="$YT/bin:$PATH" "$BIN/$who" & p=$!; sleep 1.5; keys +29 32 -29 w500; has $who "yt-dlp and QuickJS"; $PROBE type 'https://tube.example/bad'; sleep 0.2; shot player-fetch; keys 28 w2500
    has $who "This video is private"; [ -x "$helpers/yt-dlp" ] && [ -x "$helpers/qjs" ] && [ -s "$helpers/checked" ] || fail "the programs for downloading are not there: $(ls -la "$helpers")"
    : > "$YT/asked"; keys +29 30 -29; $PROBE type 'https://tube.example/slow'; keys 28 w1500; has $who "A film from far away"; has $who "per second"; shot player-fetching
    press Cancel; sleep 0.5; ls -A "$HOME/Videos" | grep . && fail "the unfinished download was left behind"; n=$(wc -l < "$YT/late" 2>/dev/null); sleep 2.5; [ "$n" = "$(wc -l < "$YT/late" 2>/dev/null)" ] || fail "the download went on after Cancel"
    press "720p"; sleep 0.2; holds 'quality = 2'; keys +29 30 -29; $PROBE type 'https://tube.example/fine'; keys 28 w1500; has $who "far away [x1].mp4"; shot player-fetched
    grep -F "height<=?720" "$YT/args" > /dev/null && grep -F -- "--js-runtimes quickjs:$helpers/qjs" "$YT/args" > /dev/null || fail "yt-dlp was told $(cat "$YT/args")"
    [ ! -s "$YT/asked" ] || fail "the programs were looked up twice in a day"; press Play; sleep 1; says PlaybackStatus Playing; has $who "far away [x1]"
    kill $p; wait $p 2>/dev/null; who=bloody-settings
}

# PDF files, a book and a comic, and damaged ones.
documents() {
    who=bloody-documents; d=$(mktemp -d); python3 -I tests/documents.py "$d" || fail "no documents to open"
    "$BIN/$who" "$d/trees.pdf" & p=$!; sleep 2.5; shot documents
    if [ -n "${LOOK:-}" ]; then
        keys 67 w500; shot documents-side; keys +29 25 -29 w500; shot documents-print; keys 1 w200; kill $p; "$BIN/$who" "$d/walk.epub" & p=$!; sleep 3; shot documents-book; kill $p
        "$BIN/$who" "$d/locked.pdf" & p=$!; sleep 1.5; shot documents-locked; kill $p; return
    fi
    tree $who; has $who "1 of 5"; has $who "The first page tells of oaks"
    # Pages, the contents, and back again.
    keys 109 w600; has $who "2 of 5"; has $who "thousand years"; keys 107 w600; has $who "5 of 5"; keys 102 w500; has $who "1 of 5"
    keys 67 w400; has $who "The map"; shot documents-side; press "The map"; sleep 0.5; has $who "4 of 5"; shot documents-map; keys +56 105 -56 w400; has $who "1 of 5"; keys 67 w300; lacks $who "The map"
    keys +29 34 -29 w300; $PROBE type 3; keys 28 w500; has $who "3 of 5"; keys 102 w400
    # Finding, over all pages.
    keys +29 33 -29 w300; $PROBE type birch; sleep 1.5; has $who "1 of 7"; keys 28 w400; has $who "2 of 7"; has $who "2 of 5"; shot documents-find; keys +42 28 -42 +42 28 -42 w500; has $who "7 of 7"; has $who "5 of 5"; keys 1 w300 102 w400; lacks $who "7 of 7"
    # Picking text: a word, from one line to the next, and the whole page.
    copied() { keys +29 46 -29 w300 +29 33 -29 w200 +29 30 -29 111 +29 47 -29 w400; python3 tests/a11y.py $who --read Find | grep -F -- "$1" > /dev/null || fail "not copied: $1, but $(python3 tests/a11y.py $who --read Find)"; keys 1 w300; }
    keys +29 11 -29 w800; shot documents-page; $PROBE pointer 1280x720 496,139 496,139 w300; copied Guide; python3 tests/a11y.py $who --read Find 2>/dev/null | grep Trees > /dev/null && fail "more than a word was picked"
    $PROBE pointer 1280x720 +497,139 m560,160 m520,189 w200 -520,189 w200; shot documents-picked; copied "Trees"; copied "The first"
    keys +29 30 -29 w200; copied "More on the web."
    # Links: inside, and an address, which is shown first.
    $PROBE pointer 1280x720 m480,283 w300; has $who "https://example.org/trees"; $PROBE pointer 1280x720 480,283 w400; has $who "No program is set up"; $PROBE pointer 1280x720 480,235 w500; has $who "3 of 5"; keys +56 105 -56 w400; has $who "1 of 5"
    # Larger, by keys and by the wheel, and side by side.
    keys +29 13 -29 w600 +29 13 -29 w800; shot documents-large; keys 108 108 108 w600; shot documents-large; keys +29 2 -29 w500
    # Where it was is remembered.
    keys 109 109 w2200; has $who "3 of 5"; kill $p; wait $p 2>/dev/null; "$BIN/$who" "$d/trees.pdf" & p=$!; sleep 2; keys 109 w400; keys +29 16 -29 w800; wait $p 2>/dev/null; "$BIN/$who" "$d/trees.pdf" & p=$!; sleep 2; has $who "4 of 5"
    # Printing: a plain PDF file goes to the printer as it is, one page of it by its number.
    cat > "$d/lp" <<SH
#!/bin/sh
echo "\$@" > "$d/printed"; for f; do :; done; cp "\$f" "$d/sheet.pdf"
SH
    chmod +x "$d/lp"; kill $p; wait $p 2>/dev/null; PATH="$d:$PATH" "$BIN/$who" "$d/trees.pdf" & p=$!; sleep 2
    keys +29 25 -29 w500; shot documents-print; press "Page 4"; press Print; sleep 1; has $who "Sent to the printer"; grep -F -- "-P 4 -- $d/trees.pdf" "$d/printed" > /dev/null || fail "lp was told $(cat "$d/printed")"; kill $p; wait $p 2>/dev/null
    # With a password, which never goes to the printer either.
    PATH="$d:$PATH" "$BIN/$who" "$d/locked.pdf" & p=$!; sleep 2; has $who "This document has a password"; $PROBE type wrong; keys 28 w1200; has $who "That is not the password"; shot documents-locked; $PROBE type sesame; keys 28 w1500; has $who "1 of 5"; has $who "The first page"
    keys +29 25 -29 w500; press Print; sleep 1.5; head -c 5 "$d/sheet.pdf" | grep %PDF > /dev/null && ! grep -a Encrypt "$d/sheet.pdf" > /dev/null || fail "the locked document was not printed"; ls "${XDG_RUNTIME_DIR:-/nowhere}" | grep bloody-print && fail "the copy for the printer was left behind"; kill $p; wait $p 2>/dev/null
    # A book: chapters, a link, larger text.
    "$BIN/$who" "$d/walk.epub" & p=$!; sleep 3; has $who "Setting out"; has $who "a tree & a café"; shot documents-book; a=$(python3 tests/a11y.py $who | grep -o '1 of [0-9]*' | head -1)
    keys 67 w400; press "The last word"; sleep 0.8; has $who "that was the lantern"; shot documents-book-end; press "Setting out"; sleep 0.5; press "Larger text"; press "Larger text"; press "Larger text"; sleep 1.5; b=$(python3 tests/a11y.py $who | grep -o '1 of [0-9]*' | head -1)
    [ "${b#1 of }" -gt "${a#1 of }" ] || fail "larger text needs no more pages: $a, $b"; shot documents-book-large; holds 'text_size = 14.0'; kill $p; wait $p 2>/dev/null
    # A comic from right to left, with a damaged page.
    "$BIN/$who" "$d/ink.cbz" & p=$!; sleep 2; has $who "1 of 10"; shot documents-comic; keys 105 w600; has $who "2 of 10"; keys 106 w400; has $who "1 of 10"; keys 68 w300; press View; press "Two pages side by side"; sleep 0.5; keys 109 w700; has $who "2 of 10"; has $who "Page 3"; shot documents-two; keys 109 109 w700; shot documents-hole; kill $p; wait $p 2>/dev/null
    for f in broken.pdf broken.epub; do "$BIN/$who" "$d/$f" & p=$!; sleep 1.5; has $who "It may be damaged"; kill $p; wait $p 2>/dev/null; done; shot documents-broken
    "$BIN/$who" "$d/broken.cbz" & p=$!; sleep 1.5; has $who "but not this one"; kill $p; wait $p 2>/dev/null; "$BIN/$who" "$d/cut.cbz" & p=$!; sleep 1.5; has $who "1 of"; kill $p; wait $p 2>/dev/null; "$BIN/$who" "$d/notes.txt" & p=$!; sleep 1.5; has $who "but not this one"; shot documents-unknown; kill $p; wait $p 2>/dev/null
    "$BIN/$who" & p=$!; sleep 1.5; has $who "Open a PDF file, a book or a comic"; shot documents-empty; kill $p; wait $p 2>/dev/null; pgrep -f paper-worker > /dev/null && fail "a helper stayed behind"
    who=bloody-settings
}

# With a real gnome-keyring, whose data is thrown away afterwards.
passwords() {
    who=bloody-passwords; export XDG_DATA_HOME=$(mktemp -d)
    gk=$(printf 'open sesame' | gnome-keyring-daemon --daemonize --login 2>/dev/null); eval "export $(echo "$gk" | tr '\n' ' ')"; gnome-keyring-daemon --start --components=secrets > /dev/null 2>&1; sleep 1
    printf 'hunter2' | secret-tool store --label='Mail for Ana' service imap account ana || fail "secret-tool could not store"
    "$BIN/$who" & p=$!; sleep 2.5; shot passwords
    [ -n "${LOOK:-}" ] && { keys 15 w100 15 w100; press "Mail for Ana"; sleep 0.5; shot passwords; kill $p; return; }
    tree $who; has $who "Mail for Ana"; has $who "Opened by signing in"
    press "Mail for Ana"; sleep 0.4; has $who "imap"; lacks $who hunter2; press Show; sleep 0.5; has $who hunter2; press Hide; sleep 0.3; lacks $who hunter2
    # A new one, seen by other programs.
    keys +29 49 -29 w500; $PROBE type 'Library'; keys 15; $PROBE type 'ana.b'; keys 15; $PROBE type 'books.example'; keys 15; $PROBE type 'pa55 w0rd'; sleep 0.3; lacks $who 'pa55'; shot passwords-new; keys 28 w1200
    has $who "Library ana.b"; [ "$(secret-tool lookup username ana.b url books.example)" = 'pa55 w0rd' ] || fail "the new password did not arrive"
    # Copied for a while.
    press "Library ana.b"; sleep 0.3; keys +29 +42 46 -42 -29 w500; has $who "The clipboard forgets it"; keys +29 33 -29 +29 47 -29 w400; python3 tests/a11y.py $who --read "Search passwords" | grep -F 'pa55 w0rd' > /dev/null || fail "nothing was copied"; has $who "Nothing found"
    keys 1 w300; $PROBE type 'books'; sleep 0.4; has $who "Library"; lacks $who "Mail for Ana"; shot passwords-find; keys 1 w300
    # Changed here, and by another program.
    press "Library ana.b"; sleep 0.3; keys 60 w800; has $who "Edit the entry"; keys +29 30 -29; $PROBE type 'Town library'; press "Make one up"; sleep 0.3; shot passwords-edit; press Save; sleep 1; has $who "Town library"
    new=$(secret-tool lookup username ana.b url books.example); [ ${#new} = 20 ] || fail "the made-up password is '$new'"
    printf 'hunter3' | secret-tool store --label='Mail for Ana' service imap account ana; printf x | secret-tool store --label=Other a b; sleep 1; has $who Other
    press "Mail for Ana"; press Show; sleep 0.5; has $who hunter3; press Edit; sleep 0.8; has $who "Another program made this entry"; keys 1 w300
    press Other; sleep 0.3; press "Delete for good"; sleep 0.5; has $who "Delete this password?"; keys 15 28 w1000; secret-tool lookup a b > /dev/null && fail "the entry was not deleted"
    # Locking, and the store's own question for the password.
    press "Opened by signing in"; sleep 0.3; press Lock; sleep 1; has $who "This keyring is locked"; lacks $who "Town library"; shot passwords-locked
    press Unlock; sleep 2; shot passwords-ask; $PROBE type 'open sesame'; keys 28 w1500; has $who "Town library"
    sleep 20; keys +29 33 -29 +29 30 -29 +29 47 -29 w400; python3 tests/a11y.py $who --read "Search passwords" | grep -F 'pa55' > /dev/null && fail "the clipboard still holds the password"
    kill $p; wait $p 2>/dev/null; pkill -u "$(id -u)" gnome-keyring-d; who=bloody-settings
}

# A laptop made of files, and then the real computer, whatever that is.
hardware() {
    who=bloody-hardware; pc=$(mktemp -d); python3 tests/hardware.py "$pc"; export BLOODY_HARDWARE=$pc
    python3 tests/hardware.py "$pc" run & mover=$!
    "$BIN/$who" & p=$!; sleep 1
    if [ -n "${LOOK:-}" ]; then for page in ${PAGES:-}; do press "$page"; sleep 1.5; shot "hardware-$page"; done; sleep 6; shot hardware; kill $p $mover; return; fi
    has $who "Model: LENOVO 21CBS0"; has $who "Example Linux 13"; lacks $who "Default string"; has $who "anas-laptop"; shot hardware; tree $who
    press Processor; sleep 4; has $who "Example(R) Core(TM) 7 CPU"; has $who "Cores: 2"; has $who "Threads: 4"; has $who "Cache, level 1: 160 kB"; has $who "Cache, level 3: 12 MB"; has $who "Top speed: 4.70 GHz"; has $who "Load: 50%"; has $who "Can run virtual machines: Yes"; shot hardware-processor
    press Memory; has $who "In use: 25%"; has $who "Swap space: 1.0 GB of 8.2 GB"; shot hardware-memory
    press Graphics; has $who "Display: DELL U2720Q"; has $who "3840 × 2160"; has $who "60 × 34 cm"; has $who "Driver: i915"; lacks $who "DP-1"; shot hardware-graphics
    press Drives; has $who "Samsung SSD 980 PRO 512GB (nvme0n1)"; has $who "Solid-state drive"; has $who ", at /'"; has $who "S5GXNX0SECRET"; lacks $who loop0; has $who "Reading: 1"; shot hardware-drives
    press Network; has $who "Wi-Fi"; has $who "Hardware address: 00:11:22:33:44:55"; has $who "Receiving: 2"; shot hardware-network
    press "USB devices"; has $who "Logitech USB Receiver"; has $who "Driver: usbhid"; lacks $who "1d6b"
    press "PCI devices"; has $who "1234:abcd"; has $who "(iwlwifi)"; shot hardware-pci
    press Battery; has $who "SANYO 5B10W"; has $who "Charge: 81%"; has $who "84%"; has $who "Power: 15.3 W"; shot hardware-battery
    press Sensors; has $who "Package id 0: 52.5 °C"; has $who "−3.2 °C"; has $who "Fan 1: 2,450 turns"; shot hardware-sensors
    press System; has $who "Secure Boot: Yes"; has $who "Running for: 2 d 3 h 4 min"; tree $who
    # Something is unplugged.
    rm -r "$pc/sys/bus/usb/devices/1-4"; sleep 6; lacks $who "USB devices"
    press "Copy a report"; has $who "The report was copied"
    python3 tests/hardware.py "$pc"; "$BIN/$who" --report > "$out/hardware-report.txt"; grep -F "SANYO 5B10W" "$out/hardware-report.txt" > /dev/null || fail "the report lacks the battery"
    grep -E "SECRET|anas-laptop|00:11|at /" "$out/hardware-report.txt" && fail "the report tells whose computer it is"
    kill $p $mover; unset BLOODY_HARDWARE
    "$BIN/$who" --report > "$out/hardware-real.txt"; grep -F "== Processor ==" "$out/hardware-real.txt" > /dev/null || fail "nothing is known about the real computer"
    who=bloody-settings
}

settings() {
    . tests/system.sh; mkdir -p "$XDG_CONFIG_HOME/autostart" "$XDG_DATA_HOME/applications"
    printf '[Desktop Entry]\nType=Application\nName=Notes\nExec=true\nMimeType=text/plain;\n' > "$XDG_DATA_HOME/applications/notes.desktop"
    printf '[Desktop Entry]\nType=Application\nName=Surfer\nExec=true\nMimeType=x-scheme-handler/http;x-scheme-handler/https;text/html;\n' > "$XDG_DATA_HOME/applications/surfer.desktop"
    sed 's/Surfer/Diver/' "$XDG_DATA_HOME/applications/surfer.desktop" > "$XDG_DATA_HOME/applications/diver.desktop"
    printf '[Desktop Entry]\nType=Application\nName=Backup\nExec=true\n' > "$XDG_CONFIG_HOME/autostart/backup.desktop"
    if [ -n "${LOOK:-}" ]; then
        units
        for page in ${PAGES:-network bluetooth looks wallpaper screens sound printers keyboard language access power clock startup programs firewall services logs about}; do
            "$BIN/bloody-settings" $page & p=$!; sleep 1.7; shot "settings-$page"; kill $p; wait $p 2>/dev/null
        done
        kill $mock $units $own; return
    fi
    "$BIN/bloody-settings" network & p=$!; sleep 1.5; tree bloody-settings; has bloody-settings "Garden: Password"; has bloody-settings "enp1s0: 192.168.1.20"
    # A wrong password, then the right one; other addresses keep the password.
    press "Garden: Password"; $PROBE type 'wrong horse'; keys w100 28 w900; has bloody-settings "The password does not work"; shot settings-password
    $PROBE type 'correct horse'; keys w100 28 w900; has bloody-settings "Garden: Connected"
    press "Garden: Connected" "Get the address automatically"; shot settings-link
    keys 15 w50 15 w50; $PROBE type '10.0.0.300'; press Save; has bloody-settings "Please check: Address"; keys 1 w200
    press "Garden: Connected" Save; called "'psk': 'correct horse'}, 'ipv4': {'method': 'auto'"
    press Work; called "ActivateConnection ['/org/freedesktop/NetworkManager/Settings/2'"
    press "Airplane mode"; called "Set WirelessEnabled False"; called "Set Powered False"; press "Airplane mode"
    press Bluetooth "Keyboard K3: Pair"; has bloody-settings "'004711'"; shot settings-pair; press Pair; called "pairing confirmed"; called "Connect []"; has bloody-settings "Keyboard K3: Connected"
    press Appearance Dark Green; holds 'mode = "dark"'; holds 'accent = "#3a944a"'; press Light
    press "Blood red"; holds 'accent = "#b3121d"'; press "Mouse pointer: Bloody, in the accent colour" Adwaita; holds 'cursor_theme = "Adwaita"'; press "Mouse pointer: Adwaita" "Bloody, in the accent colour"; holds 'cursor_theme = ""'
    press Wallpaper sea.svg; grep "^wallpaper = .*/sea.svg" "$settings" > /dev/null || fail "the wallpaper was not kept"
    press Keyboard "Add a layout"; $PROBE type german; sleep 0.3; shot settings-chooser; keys 28 w400; holds 'layouts = ["us", "de"]'; press "German"; holds "current = 1"; press "Remove: English (US)"; holds 'layouts = ["de"]'
    # A display turned the wrong way comes back by itself or with Escape, and stays when somebody says so.
    turned() { wlr-randr | grep "Transform: $1" > /dev/null || fail "the display is not turned: $1"; }
    press Displays "Rotation: None"; keys 108 w200 108 w200 28 w900; has bloody-settings "Keep these settings?"; turned 180; keys 1 w600; turned normal
    press "Rotation: None" "180°"; sleep 0.5; press Keep; turned 180; grep "^HEADLESS-1 = .*180" "$settings" > /dev/null || fail "the display's settings were not kept"
    press "Rotation: 180°" None; sleep 0.5; press Keep
    press Printers Pause; called "PrinterSetEnabled ['Office', False]"; has bloody-settings "Office Laser: Paused"; press Cancel; called "cancel Office-7"
    press "Both sides: None" DuplexNoTumble; called "lpoptions -p Office -o Duplex=DuplexNoTumble"
    # Avahi knows one that CUPS found too, one that is new, and one that needs a driver.
    echo '[["Hall Printer","_ipp._tcp","hall.local","10.0.0.7",631,["pdl=image/urf","rp=ipp/print"]],["Attic","_ipp._tcp","attic.local","10.0.0.8",631,["pdl=application/pdf","rp=ipp/print","UUID=77-a"]],["Old","_ipp._tcp","old.local","10.0.0.9",631,["pdl=application/postscript"]]]' > "$sys/near"
    press "Add a printer"; sleep 0.6; lacks bloody-settings "'Old'"; has bloody-settings "'Attic'"; [ "$(python3 tests/a11y.py bloody-settings | grep -c "button 'Hall Printer'")" = 1 ] || fail "a printer is listed twice"
    press "Hall Printer"; shot settings-printer; keys 28 w600; called "PrinterAdd ['Hall_Printer', 'ipp://hall.local/ipp/print', 'everywhere', 'Hall Printer', '']"; has bloody-settings "Hall Printer"
    press Remove; has bloody-settings "Remove the printer?"; press Cancel
    press "Lock and power" "Lock the screen after: 10 minutes" "5 minutes"; holds "after_minutes = 5"
    press "Date and time" "Time zone: Europe/Berlin"; $PROBE type tokyo; keys w200 28 w500; called "SetTimezone ['Asia/Tokyo', True]"
    press "Set the time automatically"; sleep 0.3; called "SetNTP [False, True]"; press Set; called "SetTime ["
    press "Startup programs" Backup; grep "^X-GNOME-Autostart-enabled=false" "$XDG_CONFIG_HOME/autostart/backup.desktop" > /dev/null || fail "Backup still starts"
    press "Add a program" Notes; [ -e "$XDG_CONFIG_HOME/autostart/notes.desktop" ] || fail "Notes was not added"; press "Remove: Notes"; [ ! -e "$XDG_CONFIG_HOME/autostart/notes.desktop" ] || fail "Notes was not removed"
    press "Default programs" "Web pages: Diver" Surfer; has bloody-settings "Web pages: Surfer"; grep "^x-scheme-handler/https=surfer.desktop" "$XDG_CONFIG_HOME/mimeapps.list" > /dev/null || fail "the browser was not changed"
    press Language "Language: English" Français; sleep 0.5; holds 'language = "fr"'; has bloody-settings "Langue: Français"; shot settings-french; tree bloody-settings
    grep ERROR "$sys/calls" && fail "the services were called wrongly"; cp "$sys/calls" "$out/settings-calls.txt"; cp "$settings" "$out/settings-kept.toml"
    kill $p $mock
}

# The pages about services, the journal and the firewall.
admin() {
    . tests/system.sh; units; work=$(mktemp -d)
    # Each step needs the one before.
    fail() { echo "FAIL: $*"; tail -5 "$sys/calls"; shot settings-failed; kill $p $mock $units $own; exit 1; }
    "$BIN/bloody-settings" services & p=$!; sleep 1.5; has bloody-settings "ssh.service, Running"; lacks bloody-settings "broken.service, Failed"; shot settings-services
    press "ssh.service, Running"; sleep 0.3; shot settings-unit; press "Start with the computer"; called "system DisableUnitFiles [['ssh.service'], 'False']"; called "system Reload []"
    press Stop; called "system StopUnit ['ssh.service', 'replace']"; sleep 0.8; has bloody-settings "button 'Start'"; press Start; sleep 0.8; has bloody-settings "button 'Restart'"
    # Without the password nothing happens, and a note says so.
    touch "$sys/refuse"; press Restart; sleep 0.4; has bloody-settings "the password was not given"; shot settings-refused; rm "$sys/refuse"; press Close
    press Failed; press "broken.service, Failed" Start; sleep 0.8; has bloody-settings "broken.service did not start properly"
    # The log of one service, for which the system's journal needs the password.
    press "Show the log"; sleep 0.8; called "pkexec /usr/lib/bloody-de/read-journal system --lines=500 --unit=broken.service --boot=0"; has bloody-settings "Failed to start: Datei"
    press Services Running "dbus.service, Running" Stop; sleep 0.3; has bloody-settings "Without it you may lose your work"; shot settings-vital; press Cancel; grep "StopUnit \['dbus" "$sys/calls" && fail "D-Bus was stopped"
    press "My own"; sleep 0.5; has bloody-settings "pipewire.service, Running"; press All "notes.service, Stopped" "Start at every login"; called "own EnableUnitFiles [['notes.service'], 'False', 'False']"; press Close
    # Two hundred rows by keyboard.
    press System; sleep 0.5; press All "backup.timer, Waiting" Close; keys w200 107 w300; has bloody-settings "ssh.service, Running"; shot settings-all
    press Logs; sleep 0.8; lacks bloody-settings "News"; has bloody-settings "Only errors, "; has bloody-settings "weird: red bytes"; shot settings-logs; tree bloody-settings
    press "Follow new entries"; sleep 1.5; has bloody-settings "sshd: News 1"; press "Stop following"; sleep 0.5; pgrep -f 'tests/journalctl|bin/journalctl' > /dev/null && fail "journalctl was left behind"
    press "Everything" "Only errors"; sleep 0.6; has bloody-settings "1 entry"; press "Only errors" "Everything"; sleep 0.6
    press "Show earlier entries"; sleep 0.8; has bloody-settings "700 entries"
    press "Save to a file"; sleep 0.4; keys +29 30 -29; $PROBE type "$work/kept.log"; keys w100 28 w600; [ "$(grep -c 'Entry number' "$work/kept.log")" = 696 ] || fail "the log was not saved"
    touch "$sys/refuse"; press "System log"; sleep 0.6; has bloody-settings "only be read with an administrator"; shot settings-logs-refused; rm "$sys/refuse"; press "Try again"; sleep 0.8; has bloody-settings "Entry number"
    # Devices nearby: the firewall lets their answers in, and Avahi can be turned off and on.
    press Network; sleep 0.8; has bloody-settings "here.local"; has bloody-settings "other devices out in the zone public"; $PROBE pointer 1280x720 s800,500 s800,500 s800,500 s800,500 s800,500 w300; shot settings-near; tree bloody-settings
    press "Let them in"; sleep 0.5; called "system now addService  ['public', 'mdns', 0]"; called "system kept addService 0 ['mdns']"; lacks bloody-settings "other devices out"
    near="Find devices in the local network"
    press "$near"; sleep 0.8; called "system StopUnit ['avahi-daemon.socket', 'replace']"; called "system DisableUnitFiles [['avahi-daemon.socket', 'avahi-daemon.service'], 'False']"; lacks bloody-settings "here.local"
    press "$near"; sleep 0.8; called "system StartUnit ['avahi-daemon.service', 'replace']"; has bloody-settings "here.local"
    press Firewall; sleep 0.6; has bloody-settings "enp1s0: public"; shot settings-firewall; tree bloody-settings
    press "Let in a service" kdeconnect; sleep 0.5; called "system now addService  ['public', 'kdeconnect', 0]"; called "system kept addService 0 ['kdeconnect']"; press "Remove: ssh"; sleep 0.4; called "system kept removeService 0 ['ssh']"
    press "virbr0: trusted" home; sleep 0.5; called "system now changeZoneOfInterface  ['home', 'virbr0']"; called "system kept removeInterface 2 ['virbr0']"; called "system kept addInterface 1 ['virbr0']"
    press "enp1s0: public" home; sleep 0.4; called "'zone': 'home'"
    press "Usual zone: public" home; sleep 0.5; called "system now setDefaultZone  ['home']"; press "Zone: public" home; sleep 0.4; has bloody-settings "Remove: 8080 TCP"; $PROBE pointer 1280x720 s800,400 w300; press "Remove: 8080 TCP"; sleep 0.4; called "system kept removePort 1 ['8080', 'tcp']"
    press UDP; click Port; $PROBE type 5353; sleep 0.2; press Open; sleep 0.5; called "system kept addPort 1 ['5353', 'udp']"
    touch "$sys/refuse" "$sys/hide"; press "Remove: 5353 UDP"; sleep 0.5; has bloody-settings "the password was not given"; rm "$sys/refuse" "$sys/hide"
    cp "$sys/calls" "$out/admin-calls.txt"
    grep ERROR "$sys/calls" && fail "the services were called wrongly"
    kill $p $mock $units $own
}

packages() {
    . tests/system.sh; python3 tests/packagekit.py "$sys" & pk=$!; who=bloody-packages
    for i in $(seq 50); do [ -e "$sys/packagekit" ] && break; sleep 0.1; done
    fail() { echo "FAIL: $*"; tail -5 "$sys/calls"; shot packages-failed; kill $p $mock $pk; exit 1; }
    if [ -n "${LOOK:-}" ]; then
        "$BIN/bloody-packages" cow & p=$!; sleep 1.7; shot packages; press "cowsay"; sleep 0.4; shot packages-about; keys 28; kill $p $mock $pk; return
    fi
    "$BIN/bloody-packages" & p=$!; sleep 1.5; has $who "Type a name"; $PROBE type cow; keys w100 28 w500
    has $who "'cowsay'"; has $who "cowsay-off, Installed"; shot packages; tree $who
    # What comes along is shown before anything happens.
    press cowsay; sleep 0.3; has $who "described at length"; has $who "Size: 1.2 MB"; shot packages-about
    press Install; sleep 0.4; has $who "'perl'"; called "packagekit InstallPackages 6 ['cowsay']"; shot packages-plan; ! grep -F "InstallPackages 2" "$sys/calls" || fail "it did not wait for the answer"
    press Cancel; sleep 0.3; press cowsay Install; sleep 0.3; press Install; sleep 0.5; called "packagekit InstallPackages 2 ['cowsay']"; has $who "Finished."; has $who "cowsay, Installed"
    # Without the password nothing changes.
    touch "$sys/refuse"; press cowsay-off,\ Installed Remove; sleep 0.3; press Remove; sleep 0.4; has $who "the password was not given"; has $who "cowsay-off, Installed"; rm "$sys/refuse"
    # New keys and licences are asked about, also a second time if the first answer was no.
    touch "$sys/key"; press xcowsay Install; sleep 0.3; press Install; sleep 0.4; has $who "1111 2222 3333"; shot packages-key; press Cancel; sleep 0.3; ! grep -F InstallSignature "$sys/calls" || fail "an unwanted key was taken"
    press xcowsay Install; sleep 0.3; press Install; sleep 0.4; press "Trust it"; sleep 0.5; called "packagekit InstallSignature 1 ABCD1234 xcowsay;1.6;all;main"; has $who "xcowsay, Installed"
    press Installed; sleep 0.5; press Search; sleep 0.3; $PROBE type eula; keys w100 28 w400; press eula-app Install; sleep 0.3; press Install; sleep 0.4; has $who "You must be nice"; press Accept; sleep 0.5; has $who "eula-app, Installed"
    # Something the desktop needs.
    press Installed; sleep 0.5; has $who "entries"; keys +29 38 -29; press labwc Remove; sleep 0.4; has $who "may not be able to log in again"; shot packages-vital; press Cancel; sleep 0.4
    press Updates; sleep 0.5; has $who "openssl, Security"; has $who "'bash'"; press "Look for updates"; sleep 0.4; called "packagekit RefreshCache 0"; shot packages-updates
    # A change can be stopped, and the window asks before it closes.
    touch "$sys/slow"; press "Install all"; sleep 0.4; has $who "3.5.10"; press Install; sleep 0.9; has $who "Installing updates"; shot packages-working; keys +29 17 -29 w300; has $who "Close the window?"; press Cancel; press Stop; sleep 0.4; has $who "Stopped."; rm "$sys/slow"
    press "Install all"; sleep 0.4; press Install; sleep 0.6; has $who "Restart the computer"; has $who "up to date"
    press Sources; sleep 0.4; has $who "Extras"; press Extras; sleep 0.5; called "packagekit RepoEnable extra 1"; shot packages-sources; tree $who
    grep ERROR "$sys/calls" && fail "PackageKit was called wrongly"
    kill $pk; press Installed; sleep 0.6; has $who "PackageKit is not installed"
    kill $p $mock; who=bloody-settings
}

flatpaks() {
    . tests/system.sh; cp tests/flatpak "$sys/bin/"; export FLATPAK_DIR=$sys; who=bloody-flatpak
    fail() { echo "FAIL: $*"; tail -5 "$sys/calls"; shot flatpak-failed; kill $p $mock; exit 1; }
    if [ -n "${LOOK:-}" ]; then
        flatpak remote-add --user flathub x; "$BIN/bloody-flatpak" calc & p=$!; sleep 2; shot flatpak; keys 15 15 28 w800; shot flatpak-about; kill $p $mock; return
    fi
    "$BIN/bloody-flatpak" & p=$!; sleep 1.5; press Sources; sleep 0.6; has $who "There are no sources yet"; shot flatpak-none; press "Add Flathub"; sleep 0.9; has $who "https://dl.flathub.org/repo/"
    press Search; $PROBE type calc; keys w100 28 w900; has $who "2 entries"; shot flatpak; tree $who
    python3 tests/a11y.py $who --press Calculator; sleep 0.8; has $who "read, change and delete all your files"; has $who "use these folders: /media"; has $who "Size: 5.5 MB"; shot flatpak-about
    press Install; sleep 0.8; has $who "org.kde.Platform"; shot flatpak-plan; press Install; sleep 1.2; has $who "Finished."; has $who "Calculator, Installed"; called "flatpak install --user --or-update flathub org.kde.kalk//stable --assumeyes"
    press Installed; sleep 0.7; has $who "org.kde.Platform, For other programs"
    # Start it, and remove it with what it kept.
    press Calculator Start; sleep 0.4; called "flatpak run org.kde.kalk"
    press Calculator Remove; sleep 0.6; press "Also delete its settings and files"; shot flatpak-remove; press Remove; sleep 0.9; called "flatpak uninstall --user --delete-data org.kde.kalk/x86_64/stable --assumeyes"
    press "Remove what is not needed"; sleep 0.6; has $who "org.kde.Platform"; press Remove; sleep 0.9; has $who "Nothing found"
    # For everybody the password is needed.
    press "For everybody"; sleep 0.6; press Sources; sleep 0.5; press "Add Flathub"; sleep 0.7; press Search; $PROBE type hello; keys w100 28 w900; touch "$sys/refuse"
    press "حاسبة" Install; sleep 0.8; press Install; sleep 0.8; has $who "the password was not given"; rm "$sys/refuse"; called "flatpak install --system"
    touch "$sys/slow"; press "حاسبة" Install; sleep 0.8; press Install; sleep 1.2; has $who "Installing"; shot flatpak-working; press Stop; sleep 0.6; has $who "Stopped."; rm "$sys/slow"; pgrep -f 'bin/flatpak' > /dev/null && fail "flatpak was left behind"
    # An update.
    printf '{"have": {"org.gnome.Calculator/x86_64/stable": "50.0", "org.gnome.Platform/x86_64/51": ""}, "remotes": {}}' > "$sys/system.json"
    press Updates; sleep 0.8; has $who "Calculator"; press "Install all"; sleep 0.7; press Install; sleep 0.9; has $who "up to date"; called "flatpak update --system --assumeyes"
    kill $p $mock; who=bloody-settings
}

# The pages are in tests/web.py, and what happens on them ends up in $d/log.
web() {
    who=bloody-web; d=$(mktemp -d); mkdir -p "$HOME/Downloads"; python3 -I tests/web.py "$d" & server=$!
    for i in $(seq 50); do python3 -c 'import socket; socket.create_connection(("127.0.0.1", 8800))' 2>/dev/null && break; sleep 0.1; done
    told() { for i in $(seq 30); do grep -Fx -- "$1" "$d/log" > /dev/null && return; sleep 0.1; done; fail "the page did not notice: $1"; }
    soon() { for i in $(seq 40); do python3 tests/a11y.py $who | grep -F -- "$1" > /dev/null && return; sleep 0.1; done; has $who "$1"; }
    reads() { for i in $(seq 30); do python3 tests/a11y.py $who --read "$1" 2>/dev/null | grep -F -- "$2" > /dev/null && return; sleep 0.1; done; fail "$1 does not read $2"; }
    copied() { keys +29 38 -29 w200 111 +29 47 -29 w300; python3 tests/a11y.py $who --read "Address or search" | grep -F -- "$1" > /dev/null || fail "not copied: $1, but $(python3 tests/a11y.py $who --read "Address or search")"; keys 1 w300; }
    # A place on the page, whose corner is below the tabs and the address.
    on() { x=$1; y=$2; shift 2; $PROBE pointer 1280x720 $((x + 90)),$((y + 115)) "$@" w300; }
    visit() { keys +29 38 -29 w200; $PROBE type "$1"; keys 28 w900; }
    page=http://localhost:8800
    "$BIN/$who" $page/ & p=$!; if [ -n "${LOOK:-}" ]; then sleep 4; else soon "Web page: Trees & co"; sleep 1; fi; shot web
    if [ -n "${LOOK:-}" ]; then
        on 100 225; sleep 0.5; shot web-ask; keys 1 w300; on 340 275; sleep 0.5; shot web-list; keys 1 w300; on 100 325; sleep 0.5; shot web-strip; on 120 375; sleep 0.5; shot web-note
        visit https://localhost:8843/; sleep 1; shot web-cert; visit http://localhost:8899/; shot web-failed
        keys +29 51 -29 w500; shot web-prefs; keys 1 w200 +29 32 -29 w300 +29 35 -29 w500; shot web-history; keys +29 36 -29 w500; shot web-loads; keys +29 20 -29 w500; shot web-start; keys 68 w500; shot web-menu; kill $p $server; return
    fi
    reads "Web page: Trees & co" "Birch, oak and birch again."; tree $who
    # Questions of the page.
    on 100 225; soon "localhost:8800 says"; has $who "Your favourite tree?"; shot web-ask; keys +29 30 -29 w100; $PROBE type birch; keys 28; told "answer birch"
    on 340 225; soon "Hello <b>there</b>"; keys 28; told alerted
    on 560 225; soon "Really?"; press Cancel; told "sure false"; on 560 225; soon "Really?"; press OK; told "sure true"
    # Typing, and the clipboard both ways.
    on 100 275; $PROBE type "ash tree"; told "typed ash tree"; keys +29 30 -29 +29 46 -29 w600; copied "ash tree"; keys +29 38 -29 w200; $PROBE type "from outside"; keys +29 30 -29 +29 46 -29 w200 1 w300; on 100 275; keys +29 30 -29 +29 47 -29 w500; told "typed from outside"
    on 340 275; sleep 0.4; has $who "elm"; shot web-list; keys 108 28 w300; told "chose elm"
    printf 'a leaf' > "$HOME/Downloads/leaf.txt"; on 510 275; sleep 0.8; has $who leaf.txt; shot web-file; keys 102 w200 28; told "file leaf.txt a leaf"
    on 100 325; soon "wants to know where you are"; shot web-strip; press "Don’t allow"; told "no place 1"
    # Scrolling, and keys that pages use.
    on 300 450 s300,500 s300,500 s300,500; sleep 0.6; grep '^at [1-9]' "$d/log" > /dev/null || fail "the page does not scroll"; on 800 20; keys 60; told "key F2"; keys 102 w500
    # Full screen belongs to the page until Escape.
    on 340 325; sleep 1.2; told "full 1280 720"; shot web-full; lacks $who "Address or search"; keys 1 w800; soon "Address or search"
    # Tabs: links, windows that pages open, closing and opening again.
    on 300 175; soon "Web page: Second"; has $who "Close Second"; shot web-tabs; keys +29 17 -29 w500; soon "Web page: Trees & co"; keys +29 +42 20 -42 -29 w900; soon "Web page: Second"; keys +29 15 -29 w400; soon "Web page: Trees & co"
    on 560 325; told "opened true"; soon "Web page: Second"; keys +29 17 -29 w400; soon "Web page: Trees & co"; $PROBE pointer 1280x720 r190,290 w400; has $who "Copy link address"; shot web-context; press "Copy link address"; sleep 0.3; copied "$page/second"
    on 100 175; soon "Web page: Second"; keys +56 105 -56; soon "Web page: Trees & co"; press Forward; soon "Web page: Second"; press Back; soon "Web page: Trees & co"
    keys +29 33 -29 w300; $PROBE type birch; soon "Found: 2"; shot web-find; keys 28 w200 1 w200; lacks $who "Found: 2"
    keys +29 13 -29 w500; has $who "110%"; keys +29 11 -29 w300; lacks $who "110%"
    # Other programs are asked about, and files go to the downloads under a harmless name.
    on 300 375; soon "Open another program?"; has $who "mailto:ana@example.org"; shot web-outside; press Cancel
    on 40 375; soon "Downloaded"; ls "$HOME/Downloads"; [ "$(wc -c < "$HOME/Downloads/lea ves.txt")" = 7000 ] || [ -n "$(find "$HOME" -name '*lea ves.txt' -size 7000c)" ] || fail "the file did not arrive"
    visit $page/slow; keys +29 36 -29 w600; has $who " of 50 MB"; shot web-loads; press Cancel; told "slow was stopped"; has $who Cancelled; keys +29 17 -29 w400
    # A name and a password, and a page one may not want to leave.
    visit $page/locked; soon "Sign in to"; $PROBE type ana; keys 15 w100; $PROBE type wrong; keys 28; soon "was not accepted"; shot web-name; $PROBE type ana; keys 15 w100; $PROBE type sesame; keys 28; soon "Web page: Inside"
    visit $page/leave; on 100 275; $PROBE type a; visit $page/second; soon "Leave this page?"; press Stay; sleep 0.3; has $who "Web page: Leaving"; visit $page/second; soon "Leave this page?"; press Leave; soon "Web page: Second"
    # Certificates nobody vouches for, and addresses where nobody is.
    visit https://localhost:8843/; soon "cannot prove who it is"; shot web-cert; press "Open it anyway"; soon "Web page: Trees & co"; soon "you accepted a bad certificate"
    visit localhost:8899; soon "cannot be reached"; shot web-failed; visit $page/dark; reads "Web page: Colours" "Likes"
    # Bookmarks, history and suggestions.
    visit $page/second; keys +29 32 -29 w300; keys +29 24 -29 w200 1 w300; keys +29 +42 24 -42 -29 w600; has $who Second; shot web-marks; keys +29 35 -29 w600; has $who "Trees & co"; $PROBE pointer 1280x720 300,140 w100; $PROBE type seco; sleep 0.4; shot web-history; press "Remove some"; sleep 0.2; has $who "Remove Second"
    keys +29 20 -29 w400; has $who "Often visited"; shot web-start; $PROBE type tre; sleep 0.4; shot web-hints; keys 108 28; soon "Web page: Trees & co"
    # A second start opens a tab here, and the private window is a program of its own that keeps nothing.
    "$BIN/$who" $page/second; sleep 1.2; has $who "Web page: Second"
    kill $p; wait $p 2>/dev/null; grep second "$XDG_DATA_HOME/bloody-de/web/history" > /dev/null || fail "the history is not kept"
    "$BIN/$who" & p=$!; sleep 2; has $who "Often visited"; visit $page/; grep 'GET / .*seen=1' "$d/log" > /dev/null || fail "cookies are not kept"
    keys +29 51 -29 w400; has $who DuckDuckGo; shot web-prefs; press "Open the tabs from last time"; sleep 0.3; holds 'restore = true'; press "Clear browsing data…"; sleep 0.3; press Clear; soon "was cleared"; keys +29 35 -29 w500; has $who "No pages visited yet"
    kill $p; wait $p 2>/dev/null; "$BIN/$who" & p=$!; soon "Web page: Trees & co"; kill $p; wait $p 2>/dev/null
    : > "$d/log"; "$BIN/$who" --private $page/ & p=$!; soon "Web page: Trees & co"; sleep 1; grep seen=1 "$d/log" && fail "the private window has old cookies"; has $who "Private window"; shot web-private; visit $page/leave; kill $p; wait $p 2>/dev/null
    grep -r /leave "$XDG_DATA_HOME/bloody-de/web" && fail "the private window left something behind"
    sleep 1; pgrep -f WPEWebProcess > /dev/null && fail "a helper stayed behind"; kill $server; who=bloody-settings
}

for app in ${APPS:-calc view edit terminal files drag menubar settings admin packages flatpaks characters hardware archive passwords player documents web}; do $app; done
[ $code = 0 ] && echo "ok: apps"
exit $code
