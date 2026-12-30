#!/bin/sh
# Installs from the repository in a clean container, with the commands exactly as the web site shows
# them, then removes everything again: tests/repo.sh debian|arch BASE_URL [PAGE_URL]
set -eu
cd "$(dirname "$0")/.."
case $1 in debian) image=debian:trixie n=0 ;; arch) image=archlinux:base-devel n=1 ;; esac
page=$(python3 -c 'import html, re, sys, urllib.request
codes = [html.unescape(c) for c in re.findall(r"<code>(.*?)</code>", urllib.request.urlopen(sys.argv[1]).read().decode(), re.S)]
n = int(sys.argv[2]); print(codes[n]); print("#CUT"); print(codes[4 + n])' "${3:-$2/}" $n)
printf '%s\n' "$page" | docker run --rm -i --network host "$image" bash -ec '
export DEBIAN_FRONTEND=noninteractive; page=$(cat)
if command -v apt-get > /dev/null; then apt-get -qq update; apt-get -qq install -y sudo > /dev/null 2>&1; printf "APT::Get::Assume-Yes \"true\";\n" > /etc/apt/apt.conf.d/yes
else pacman-key --init 2> /dev/null; pacman-key --populate > /dev/null 2>&1; pacman -Sy --noconfirm --needed sudo > /dev/null; sudo() { if [ "$1" = pacman ]; then shift; command sudo pacman --noconfirm "$@"; else command sudo "$@"; fi; }; fi
eval "${page%%#CUT*}" > /tmp/log 2>&1 || { tail -30 /tmp/log; exit 1; }
for p in session panel desktop lock polkit keyboard calc view edit files settings portal; do
    test -x /usr/bin/bloody-$p; ldd /usr/bin/bloody-$p | grep "not found" && { echo "bloody-$p lacks a library"; exit 1; }
done
echo "installed: $(ls /usr/bin/bloody-* | wc -l) programs, signature checks on"
eval "${page##*#CUT}" > /tmp/log 2>&1 || { tail -30 /tmp/log; exit 1; }
left=$(find / -xdev \( -name "bloody-*" -o -name "bloody.*" \) -not -path "/proc/*" -not -path "*/keyrings/*" -not -path "/bloody-de.asc" -not -path "/var/cache/pacman/*" 2>/dev/null || true)
[ -z "$left" ] || { echo "left behind: $left"; exit 1; }
echo "ok: repo"'
