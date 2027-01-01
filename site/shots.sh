#!/bin/sh
# Takes the pictures on the web site from the real desktop, once per language. Runs in the Debian
# builder: BLOODY_IMAGE=bloody-de/debian build/dev.sh sh site/shots.sh BIN DATA OUT LANGUAGE...
# BIN holds the programs, DATA is what the packages install under /usr/share/bloody-de.
set -u
bin=$(realpath "$1") data=$(realpath "$2") out=$(realpath "$3"); shift 3
export LC_ALL=C.UTF-8 BLOODY_DATA=$data BIN=$bin PATH="$bin:$PATH"
export WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman LIBGL_ALWAYS_SOFTWARE=1 VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
blood="#b3121d"
export LD_LIBRARY_PATH=/opt/wgpu/lib
unset DISPLAY WAYLAND_DISPLAY 2>/dev/null

scene() { # name language mode accent wallpaper what
    rm -f "$out/$1.png"
    export XDG_RUNTIME_DIR=$(mktemp -d) HOME=$(mktemp -d) name=$1 lang=$2 what=$6 out LOGS=$(mktemp -d)
    export XDG_CONFIG_HOME=$HOME/.config XDG_DATA_HOME=$HOME/.local/share
    # The pictures show installed programs, not test entries.
    shared=$(mktemp -d); mkdir -p "$shared/icons/hicolor/scalable/apps"; cp -r session/applications "$shared/"; cp session/icons/* "$shared/icons/hicolor/scalable/apps/"; cp -r "$data/../icons/Bloody" "$shared/icons/"
    export XDG_DATA_DIRS=$shared:/usr/share
    export XCURSOR_PATH=$XDG_DATA_HOME/icons:$shared/icons:/usr/share/icons
    mkdir -p "$XDG_DATA_HOME/applications"; for f in foot footclient foot-server; do printf '[Desktop Entry]\nType=Application\nName=Foot\nHidden=true\n' > "$XDG_DATA_HOME/applications/$f.desktop"; done
    chmod 700 "$XDG_RUNTIME_DIR"; mkdir -p "$HOME/Desktop" "$HOME/Documents" "$HOME/Music" "$HOME/Pictures" "$HOME/Projects" "$XDG_CONFIG_HOME/bloody-de"
    cp "$data"/wallpapers/*.svg "$HOME/Pictures/"
    printf '# Notes\n\n- water the plants\n- try the new keyboard\n' > "$HOME/notes.md"
    cat > "$HOME/greeting.blood" <<'B'
// Says hello in a few languages.
const HELLO: [(str, str)] = [
    ("en", "Hello"), ("es", "Hola"),
    ("ja", "こんにちは"), ("ru", "Привет"),
]

fn greet(lang: str, name: str) -> String {
    for (code, word) in HELLO {
        if code == lang { return "$word, $name!" }
    }
    "Hello, $name!"
}

test "greets in Spanish" {
    assert greet("es", "Ana") == "Hola, Ana!"
}
B
    printf '[region]\nlanguage = "%s"\n[appearance]\nmode = "%s"\naccent = "%s"\nwallpaper = "%s"\n' "$lang" "$3" "$4" "$data/wallpapers/$5.svg" > "$XDG_CONFIG_HOME/bloody-de/settings.toml"
    (
        . tests/system.sh; : > "$sys/printers"
        dbus-run-session -- sh -c '
            . tests/audio.sh
            bloody-session > "$LOGS/session.txt" 2>&1 & s=$!
            for i in $(seq 1 300); do [ -S "$XDG_RUNTIME_DIR/wayland-0" ] && break; sleep 0.1; done
            export WAYLAND_DISPLAY=wayland-0
            gdbus wait --session --timeout 30 org.bloody.Panel
            wlr-randr --output HEADLESS-1 --custom-mode 1440x900
            rule() { printf "<windowRule identifier=\"%s\"><action name=\"ResizeTo\" width=\"%s\" height=\"%s\"/><action name=\"MoveTo\" x=\"%s\" y=\"%s\"/></windowRule>" "$@"; }
            rc=$(find "$XDG_RUNTIME_DIR/bloody-de" -name rc.xml)
            calc=1010 view=420; case $lang in ar|he) calc=70 view=200 ;; esac
            rules="<windowRules>$(rule bloody-files 780 520 70 70; rule bloody-edit 640 470 730 330; rule bloody-settings 920 660 440 70; rule bloody-calc 360 520 $calc 60; rule bloody-view 820 560 $view 250)</windowRules>"
            sed -i "s|</labwc_config>|$rules</labwc_config>|" "$rc"; kill -HUP $(pidof labwc); sleep 1.2
            cd "$HOME"
            case $what in
            work) bloody-files "$HOME" & sleep 2; bloody-edit "$HOME/greeting.blood" & sleep 2.2 ;;
            menu) bloody-calc & sleep 1.8; $PROBE type "12+30%*2"; $PROBE keys w100 28 w200; bloody-view "$HOME/Pictures/aurora.svg" & sleep 2; bloody-panel menu; sleep 1.2 ;;
            looks) bloody-settings looks & sleep 2.5 ;;
            esac
            grim "$out/$name.png"
            bloody-session logout; sleep 0.5; kill -9 $s $audio_pids 2>/dev/null' 
        kill $mock 2>/dev/null
    ) > "$LOGS/scene.txt" 2>&1
    [ -e "$out/$name.png" ] && echo "$name" || { echo "$name failed"; tail -20 "$LOGS/scene.txt"; }
}
for l in "$@"; do
    scene "work-$l" "$l" dark "$blood" default work
    scene "menu-$l" "$l" light "$blood" mist menu
    scene "looks-$l" "$l" light "#9141ac" paper looks
done
