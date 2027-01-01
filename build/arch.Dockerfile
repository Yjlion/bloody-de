# Builder and test image for Arch Linux.
FROM archlinux:base-devel
ARG BLOOD_VERSION
ARG BLOOD_SHA256
RUN pacman -Syu --noconfirm --needed clang lld llvm git python pkgconf pam wayland wayland-protocols \
        freetype2 harfbuzz fontconfig fribidi libxkbcommon libxcb dbus at-spi2-core glib2 \
        labwc grim wlr-randr vulkan-swrast foot python-gobject \
        noto-fonts noto-fonts-cjk noto-fonts-emoji xkeyboard-config \
    && pacman -Scc --noconfirm
RUN curl -fsSL -o /tmp/blood.tgz "https://github.com/anomalyco/blood/releases/download/v${BLOOD_VERSION}/blood-${BLOOD_VERSION}-linux-x86_64.tar.gz" \
    && echo "${BLOOD_SHA256}  /tmp/blood.tgz" | sha256sum -c - \
    && mkdir -p /opt/blood && tar xzf /tmp/blood.tgz -C /opt/blood && rm /tmp/blood.tgz \
    && ln -s /opt/blood/blood /usr/local/bin/blood
COPY --from=bloody-de/wgpu / /opt/wgpu/
ENV BLOODY_CLANG=clang
RUN useradd -m -u 1000 dev && useradd -m -u 1001 runner
# labwc carries cap_sys_nice, which containers may not grant; without it the program still runs.
RUN setcap -r /usr/bin/labwc
# Screen reader checks: Orca writes everything it speaks to its debug log.
RUN pacman -Sy --noconfirm --needed orca speech-dispatcher espeak-ng gsettings-desktop-schemas xorg-xwayland xorg-xkbcomp xorg-xdpyinfo && pacman -Scc --noconfirm
RUN pacman -Sy --noconfirm --needed pipewire pipewire-pulse wireplumber libpulse && pacman -Scc --noconfirm
# The portal service itself, to try our side of it.
RUN pacman -Sy --noconfirm --needed xdg-desktop-portal xdg-desktop-portal-wlr && pacman -Scc --noconfirm
# Network folders, and a server to reach.
RUN pacman -Sy --noconfirm --needed gvfs openssh && pacman -Scc --noconfirm
# The browser, the player, documents, archives, secrets and finding devices, with what their tests need.
RUN pacman -Syu --noconfirm --needed wpewebkit bubblewrap xdg-dbus-proxy \
        gstreamer gst-plugins-base gst-plugins-good gst-plugins-bad gst-libav \
        poppler-glib libarchive unicode-character-database hwdata \
        gnome-keyring libsecret avahi openssl gtk3 && setcap -r /usr/bin/labwc; pacman -Scc --noconfirm
