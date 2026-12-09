# The Raspberry Pi build environment for `make arm64`: Debian 12 (what Raspberry
# Pi OS Bookworm is made from) with its arm64 cross compiler, so the player runs
# on the Pi's glibc 2.36 and nothing is emulated.
#
# SDL2 loads its video and sound back ends when the game starts, but building it
# still needs their arm64 headers: X11 and Wayland for a desktop, KMSDRM (libdrm,
# gbm, EGL/GLES) for Raspberry Pi OS Lite with no desktop, and ALSA, PulseAudio
# and PipeWire for sound.
FROM debian:bookworm

RUN dpkg --add-architecture arm64 && apt-get update && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        make cmake pkg-config unzip zip ca-certificates \
        gcc-aarch64-linux-gnu g++-aarch64-linux-gnu libc6-dev-arm64-cross \
        libx11-dev:arm64 libxext-dev:arm64 libxrandr-dev:arm64 libxcursor-dev:arm64 \
        libxi-dev:arm64 libxss-dev:arm64 libxfixes-dev:arm64 libxkbcommon-dev:arm64 \
        libwayland-dev:arm64 libwayland-bin wayland-protocols libdecor-0-dev:arm64 \
        libdrm-dev:arm64 libgbm-dev:arm64 libegl-dev:arm64 libgles-dev:arm64 \
        libasound2-dev:arm64 libpulse-dev:arm64 libpipewire-0.3-dev:arm64 \
        libudev-dev:arm64 libdbus-1-dev:arm64 && \
    rm -rf /var/lib/apt/lists/*

# pkg-config answers for the Pi's libraries, not the container's own
ENV PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
# the container runs as the caller's user (so build/ stays theirs), who has no home here
ENV HOME=/tmp
