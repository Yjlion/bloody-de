# Sourced by tests that need sound: starts PipeWire with one virtual sound card.
mkdir -p "$XDG_CONFIG_HOME/pipewire/pipewire.conf.d"
cat > "$XDG_CONFIG_HOME/pipewire/pipewire.conf.d/null.conf" <<'CONF'
context.objects = [
    { factory = adapter args = {
        factory.name = support.null-audio-sink node.name = test-sink node.description = "Test speakers"
        media.class = Audio/Sink audio.position = [ FL FR ] monitor.channel-volumes = true
        adapter.auto-port-config = { mode = dsp monitor = true position = preserve }
    } }
]
CONF
pipewire > "$XDG_RUNTIME_DIR/pipewire.log" 2>&1 & audio_pids=$!
for i in $(seq 1 50); do [ -S "$XDG_RUNTIME_DIR/pipewire-0" ] && break; sleep 0.1; done
wireplumber > "$XDG_RUNTIME_DIR/wireplumber.log" 2>&1 & audio_pids="$audio_pids $!"
pipewire-pulse > "$XDG_RUNTIME_DIR/pulse.log" 2>&1 & audio_pids="$audio_pids $!"
for i in $(seq 1 50); do pactl info 2>/dev/null | grep -q "Default Sink: test-sink" && break; sleep 0.1; done
