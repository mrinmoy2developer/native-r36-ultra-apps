# arm64 Ubuntu — runs NATIVELY on M4 Mac (no QEMU needed)
# Matches the R36 Ultra's ArkOS4Clone architecture exactly
FROM --platform=linux/arm64 ubuntu:focal

RUN apt-get update && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y \
        g++ \
        libsdl2-dev \
        libsdl2-ttf-dev \
        libsdl2-mixer-dev \
        libc6-dev \
        linux-libc-dev \
    && rm -rf /var/lib/apt/lists/*

# Verify toolchain
RUN g++ --version && echo "Builder ready"