# Builder and test image for Debian 13.
FROM debian:trixie
ARG BLOOD_VERSION
ARG BLOOD_SHA256
RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates curl git python3 pkg-config binutils \
        clang-19 lld-19 llvm-19 libc6-dev libpam0g-dev \
        libwayland-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev libxkbcommon-dev \
        libxcb1-dev libxcb-randr0-dev libdbus-1-dev libatspi2.0-dev wayland-protocols \
        dpkg-dev debhelper fakeroot \
        labwc grim wlr-randr mesa-vulkan-drivers dbus dbus-daemon libglib2.0-bin \
        at-spi2-core python3-gi gir1.2-atspi-2.0 foot wev \
        fonts-noto-core fonts-noto-cjk fonts-noto-color-emoji xkb-data \
    && rm -rf /var/lib/apt/lists/*
RUN curl -fsSL -o /tmp/blood.tgz "https://github.com/anomalyco/blood/releases/download/v${BLOOD_VERSION}/blood-${BLOOD_VERSION}-linux-x86_64.tar.gz" \
    && echo "${BLOOD_SHA256}  /tmp/blood.tgz" | sha256sum -c - \
    && mkdir -p /opt/blood && tar xzf /tmp/blood.tgz -C /opt/blood && rm /tmp/blood.tgz \
    && ln -s /opt/blood/blood /usr/local/bin/blood
RUN for t in clang clang++ ; do ln -sf /usr/bin/$t-19 /usr/local/bin/$t; done; \
    for t in lld ld.lld llvm-ar llvm-profdata; do [ -e /usr/bin/$t-19 ] && ln -sf /usr/bin/$t-19 /usr/local/bin/$t; done; true
COPY --from=bloody-de/wgpu / /opt/wgpu/
# D-Bus needs the calling user to exist: 1000 locally, 1001 on GitHub runners.
RUN useradd -m -u 1000 dev && useradd -m -u 1001 runner
RUN apt-get update && apt-get install -y --no-install-recommends libfribidi-dev && rm -rf /var/lib/apt/lists/*
# Screen reader checks: Orca writes everything it speaks to its debug log.
RUN apt-get update && apt-get install -y --no-install-recommends orca speech-dispatcher speech-dispatcher-espeak-ng \
        gsettings-desktop-schemas dconf-gsettings-backend xwayland x11-xkb-utils x11-utils && rm -rf /var/lib/apt/lists/*
RUN apt-get update && apt-get install -y --no-install-recommends pipewire pipewire-pulse wireplumber pulseaudio-utils \
    && rm -rf /var/lib/apt/lists/*
# The portal service itself, to try our side of it.
RUN apt-get update && apt-get install -y --no-install-recommends xdg-desktop-portal xdg-desktop-portal-wlr && rm -rf /var/lib/apt/lists/*
# Network folders, and a server to reach.
RUN apt-get update && apt-get install -y --no-install-recommends gvfs gvfs-fuse gvfs-backends openssh-server && rm -rf /var/lib/apt/lists/*
# The browser, the player, documents, archives, secrets and finding devices, with what their tests need.
RUN apt-get update && apt-get install -y --no-install-recommends \
        libwpewebkit-2.0-dev libwpebackend-fdo-1.0-dev bubblewrap xdg-dbus-proxy \
        libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-x gstreamer1.0-plugins-bad gstreamer1.0-libav gstreamer1.0-tools \
        libpoppler-glib-dev libpango1.0-dev libxml2-dev libarchive-dev unicode-data pci.ids usb.ids \
        gnome-keyring libsecret-tools avahi-daemon avahi-utils openssl gir1.2-gtk-3.0 && rm -rf /var/lib/apt/lists/*
# GTK reads SVG icons only with this, and yt-dlp joins video and sound with ffmpeg.
RUN apt-get update && apt-get install -y --no-install-recommends librsvg2-common ffmpeg && rm -rf /var/lib/apt/lists/*
