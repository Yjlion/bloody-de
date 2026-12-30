#!/bin/sh
# Runs a script inside headless labwc with software Vulkan and a private D-Bus session.
# Usage (in the builder): tests/headless.sh script.sh [args...]
set -eu
export XDG_RUNTIME_DIR=$(mktemp -d) XDG_CONFIG_HOME=${XDG_CONFIG_HOME:-$(mktemp -d)}
chmod 700 "$XDG_RUNTIME_DIR"
# Like our session, without the compositor's own shortcuts, which would keep keys from the programs.
[ -e "$XDG_CONFIG_HOME/labwc/rc.xml" ] || { mkdir -p "$XDG_CONFIG_HOME/labwc"; echo '<labwc_config><keyboard><keybind key="W-q"><action name="Close"/></keybind></keyboard></labwc_config>' > "$XDG_CONFIG_HOME/labwc/rc.xml"; }
export WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=${OUTPUTS:-1}
export LIBGL_ALWAYS_SOFTWARE=1 VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json XKB_DEFAULT_LAYOUT=${XKB_DEFAULT_LAYOUT:-us}
unset DISPLAY WAYLAND_DISPLAY 2>/dev/null || true
exec dbus-run-session -- sh -c '
    labwc > "$XDG_RUNTIME_DIR/labwc.log" 2>&1 & pid=$!
    for i in $(seq 1 100); do [ -S "$XDG_RUNTIME_DIR/wayland-0" ] && break; sleep 0.05; done
    export WAYLAND_DISPLAY=wayland-0
    # labwc offers Xwayland to X11 programs, as in a real session.
    for x in /tmp/.X11-unix/X*; do [ -S "$x" ] && export DISPLAY=":${x##*X}"; done
    sh "$@"; code=$?
    kill $pid 2>/dev/null; wait $pid 2>/dev/null
    [ -z "${LABWC_LOG:-}" ] || cat "$XDG_RUNTIME_DIR/labwc.log"
    exit $code' sh "$@"
