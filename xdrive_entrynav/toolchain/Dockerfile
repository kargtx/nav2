# Cross-compilation Dockerfile for BMW EntryNav2 (TI DRA72x Cortex-A15, armhf)
# Based on CallMeLewis/AA-EntryNav & Jiraiya43/EntryNav2-Android-Auto toolchain environment

FROM ubuntu:20.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    gcc-arm-linux-gnueabihf \
    g++-arm-linux-gnueabihf \
    make \
    cmake \
    python3 \
    python3-pip \
    tar \
    gzip \
    zip \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /workspace

CMD ["make", "arm", "package"]
