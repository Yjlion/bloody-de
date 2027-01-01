# Helpers of the player's test in tests/apps.sh: clips, and stand-ins for curl and yt-dlp.

# A film with two sound tracks and subtitles of its own, a short one, and a song with a cover.
clips() {
    ff() { ffmpeg -loglevel error -y "$@" || fail "ffmpeg $*"; }
    for n in $(seq 10 59); do printf '%d\n00:00:%d,000 --> 00:00:%d,990\nWORDS INSIDE %d\n\n' $((n - 9)) $n $n $n; done > "$1/in.srt"
    ff -f lavfi -i testsrc2=size=640x360:rate=25:duration=60 -f lavfi -i sine=440:duration=60 -f lavfi -i sine=880:duration=60 -i "$1/in.srt" -map 0 -map 1 -map 2 -map 3 -c:v libx264 -preset ultrafast -g 25 -c:a aac -c:s srt -disposition:s:0 0 -metadata:s:a:0 language=eng -metadata:s:a:1 language=deu -metadata:s:s:0 language=fra -metadata title='The Film' "$1/1 film.mkv"
    ff -f lavfi -i testsrc2=size=360x640:rate=25:duration=4 -c:v libx264 -preset ultrafast "$1/2 tall.mp4"
    ff -f lavfi -i color=c=orange:size=300x300 -frames:v 1 "$1/cover.png"
    ff -f lavfi -i sine=330:duration=30 -i "$1/cover.png" -map 0 -map 1 -c:a libmp3lame -c:v copy -disposition:v attached_pic -metadata title='The Song' -metadata artist='Ana' -metadata album='Trees' "$1/3 song.mp3"
    rm "$1/in.srt" "$1/cover.png"
    printf 'not a film at all' > "$1/broken.mp4"
}

# What is on the web: DIR/net holds the files, under the last part of their address.
web() {
    mkdir -p "$1/bin" "$1/net"
    cat > "$1/bin/curl" <<SH
#!/bin/sh
while [ \$# -gt 1 ]; do case \$1 in --output) o=\$2; shift;; esac; shift; done
echo "\$1" >> "$1/asked"; cp "$1/net/\${1##*/}" "\$o"
SH
    cat > "$1/net/yt-dlp" <<'SH'
#!/bin/sh
echo "$@" > "$YT/args"; for a; do case $a in home:*) home=${a#home:};; temp:*) temp=${a#temp:};; esac; done
mkdir -p "$temp"; echo part > "$temp/part"
case "$*" in *bad*) echo "ERROR: [generic] This video is private"; exit 1;; esac
echo "@tA film from far away"
for n in 1 2 3 4; do echo "@p${n}000000 NA 4000000 1500000"; case "$*" in *slow*) sleep 2; echo late >> "$YT/late";; esac; done
cp "$YT/clip.mp4" "$home/far away [x1].mp4"; echo "@f$home/far away [x1].mp4"
SH
    printf '#!/bin/sh\n' > "$1/net/qjs-linux-$(uname -m)"; chmod +x "$1/bin/curl"
    (cd "$1/net" && sha256sum yt-dlp > SHA2-256SUMS)
    printf '{"assets":[{"name":"qjs-linux-%s","digest":"sha256:%s","browser_download_url":"https://github.com/quickjs-ng/quickjs/releases/download/v1/qjs-linux-%s"}]}' "$(uname -m)" "$(sha256sum < "$1/net/qjs-linux-$(uname -m)" | cut -d' ' -f1)" "$(uname -m)" > "$1/net/latest"
}
