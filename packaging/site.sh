#!/bin/sh
# Assembles what GitHub Pages serves: the web site and both signed repositories.
# packaging/site.sh DEBIAN_PACKAGES ARCH_PACKAGES OUT [BASE_URL]   with the private key in SIGNING_KEY
set -eu
root=$(cd "$(dirname "$0")/.." && pwd); mkdir -p "$3"
deb=$(realpath "$1") arch=$(realpath "$2") out=$(realpath "$3")
python3 "$root/site/build.py" "$out" ${4:-}
in_distro() { # image, name, packages, preparation
    docker run --rm -e SIGNING_KEY -e OWNER="$(id -u):$(id -g)" --tmpfs /tmp:exec -v "$root:/src:ro" -v "$3:/packages:ro" -v "$out:/site" "$1" \
        sh -ec "$4; /src/packaging/repo.sh $2 /packages /site; chown -R \$OWNER /site"
}
in_distro debian:trixie debian "$deb" "apt-get -qq update; apt-get -qq install -y --no-install-recommends apt-utils gnupg xz-utils > /dev/null"
in_distro archlinux:base-devel arch "$arch" :
du -sh "$out"
