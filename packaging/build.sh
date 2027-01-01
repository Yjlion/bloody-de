#!/bin/sh
# Builds every program for one distribution and packs it: packaging/build.sh debian|arch
# The packages end up in out/DISTRO/packages.
set -eu
d=$1; cd "$(dirname "$0")/.."
progs="session panel desktop lock polkit keyboard greeter calc view edit terminal files settings packages flatpak portal characters hardware archive passwords player documents web"
out=out/$d/release; stage=out/$d/stage
rm -rf "$stage"; mkdir -p "$out" "$stage"
export BLOODY_IMAGE=bloody-de/$d BLOOD_CPU=generic BLOODY_RPATH=/usr/lib/bloody-de
build/dev.sh sh -c "set -e
for p in $progs; do blood build \$p.main -o $out/bloody-\$p; install -Dm755 $out/bloody-\$p $stage/usr/bin/bloody-\$p; done
strip $stage/usr/bin/*
install -Dm644 /opt/wgpu/lib/libwgpu_native.so $stage/usr/lib/bloody-de/libwgpu_native.so
mkdir -p $stage/usr/share/doc; cp -r /opt/wgpu/doc $stage/usr/share/doc/bloody-de-wgpu
if [ $d = debian ]; then user=_greetd vt=7; else user=greeter vt=1; fi
put() { mkdir -p \$(dirname $stage/\$2); sed \"s/@USER@/\$user/; s/@VT@/\$vt/\" \$1 > $stage/\$2; }
put session/greeter/greetd.toml usr/share/bloody-de/greetd.toml
put session/greeter/tmpfiles.conf usr/lib/tmpfiles.d/bloody-greeter.conf
install -Dm755 session/greeter/bloody-greeter-setup $stage/usr/bin/bloody-greeter-setup
install -Dm644 session/pam/bloody-lock.$d $stage/etc/pam.d/bloody-lock
install -Dm644 -t $stage/usr/lib/systemd/user session/systemd/*
mkdir -p $stage/usr/lib/systemd/user/bloody-session.target.wants; ln -sf ../bloody-keyring.service $stage/usr/lib/systemd/user/bloody-session.target.wants/bloody-keyring.service
install -Dm644 -t $stage/usr/share/xdg-desktop-portal/portals session/portal/bloody.portal
install -Dm644 -t $stage/usr/share/xdg-desktop-portal session/portal/bloody-portals.conf
install -Dm644 -t $stage/usr/share/dbus-1/services session/portal/*.service
install -Dm644 -t $stage/usr/share/wayland-sessions session/wayland-sessions/*
install -Dm644 -t $stage/usr/share/applications session/applications/*
install -Dm644 -t $stage/usr/share/icons/hicolor/scalable/apps session/icons/*
install -Dm755 session/read-journal $stage/usr/lib/bloody-de/read-journal
install -Dm644 -t $stage/usr/share/polkit-1/actions session/polkit/*
cp VERSION $stage/usr/share/bloody-de/version
install -Dm644 -t $stage/usr/share/bloody-de/locale locale/*
install -Dm644 -t $stage/usr/share/bloody-de/wallpapers session/wallpapers/*
python3 session/characters.py $stage/usr/share/bloody-de/characters.txt
for f in /usr/share/doc/unicode-data/copyright /usr/share/licenses/unicode-character-database/LICENSE; do [ ! -e \$f ] || install -Dm644 \$f $stage/usr/share/doc/bloody-de-characters/UNICODE-LICENSE; done
python3 session/theme/make.py $stage/usr/share/icons/Bloody $stage/usr/share/bloody-de/cursors $out/boot
LD_LIBRARY_PATH=/opt/wgpu/lib $stage/usr/bin/bloody-session theme cursors $stage/usr/share/bloody-de/cursors $stage/usr/share/icons/Bloody/cursors
LD_LIBRARY_PATH=/opt/wgpu/lib $stage/usr/bin/bloody-session theme pictures $out/boot $stage/usr/share/plymouth/themes/bloody
install -Dm644 -t $stage/usr/share/plymouth/themes/bloody session/plymouth/bloody.plymouth
install -Dm755 session/plymouth/bloody-plymouth-setup $stage/usr/bin/bloody-plymouth-setup
python3 packaging/make.py $d $stage out/$d/packages"
