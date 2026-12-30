#!/bin/sh
# Makes a signed package repository: packaging/repo.sh debian|arch PACKAGES SITE
# Runs inside that distribution (packaging/site.sh does that). The private key comes from the variable
# SIGNING_KEY and only ever lives in a temporary folder in memory or on the runner.
# Result: SITE/debian (dists, pool) or SITE/arch/x86_64.
set -eu
d=$1; packages=$2; site=$3; suite=trixie
root=$(cd "$(dirname "$0")/.." && pwd)
GNUPGHOME=$(mktemp -d); export GNUPGHOME
trap 'gpgconf --kill all; rm -rf "$GNUPGHOME"' EXIT
printf '%s\n' "$SIGNING_KEY" | gpg --batch --quiet --import
unset SIGNING_KEY
key=$(gpg --with-colons --show-keys "$root/packaging/keys/bloody-de.asc" | awk -F: '/^fpr/ { print $10; exit }')
gpg --batch --list-secret-keys "$key" > /dev/null || { echo "the private key does not belong to packaging/keys/bloody-de.asc" >&2; exit 1; }
sign() { gpg --batch --yes --local-user "$key" "$@"; }
mkdir -p "$site"; cp "$root/packaging/keys/bloody-de.asc" "$site/"
case $d in
debian)
    rm -rf "$site/debian"; into=dists/$suite/main/binary-amd64
    mkdir -p "$site/debian/pool/main" "$site/debian/$into"
    cp "$packages"/*.deb "$site/debian/pool/main/"
    cd "$site/debian"
    apt-ftparchive --arch amd64 packages pool > "$into/Packages"
    gzip -9nk "$into/Packages"; xz -k "$into/Packages"
    apt-ftparchive -o APT::FTPArchive::Release::Origin=bloody-de -o APT::FTPArchive::Release::Label=bloody-de \
        -o APT::FTPArchive::Release::Suite=$suite -o APT::FTPArchive::Release::Codename=$suite \
        -o APT::FTPArchive::Release::Architectures=amd64 -o APT::FTPArchive::Release::Components=main \
        -o APT::FTPArchive::Release::Acquire-By-Hash=no release "dists/$suite" > "$GNUPGHOME/Release"
    mv "$GNUPGHOME/Release" "dists/$suite/Release"; chmod 644 "dists/$suite/Release"
    sign --clearsign -o "dists/$suite/InRelease" "dists/$suite/Release"
    sign --armor --detach-sign -o "dists/$suite/Release.gpg" "dists/$suite/Release" ;;
arch)
    rm -rf "$site/arch"; mkdir -p "$site/arch/x86_64"
    cp "$packages"/*.pkg.tar.zst "$site/arch/x86_64/"
    cd "$site/arch/x86_64"
    for f in *.pkg.tar.zst; do sign --detach-sign --no-armor "$f"; done
    repo-add --quiet --sign --key "$key" bloody-de.db.tar.gz *.pkg.tar.zst
    rm -f ./*.old ./*.old.sig
    # Pages serves no symbolic links, so pacman's file names become real files.
    for n in db files; do for s in "" .sig; do rm -f "bloody-de.$n$s"; mv "bloody-de.$n.tar.gz$s" "bloody-de.$n$s"; done; done ;;
esac
