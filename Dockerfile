FROM ubuntu:24.04

ARG SDK_VERSION=v0.50
ARG SDK_SHA256=2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        bash ca-certificates clang-18 lld-18 llvm-18 cmake ninja-build python3 \
        curl unzip make \
    && rm -rf /var/lib/apt/lists/*

RUN curl -fsSL -o /tmp/sdk.zip \
        "https://github.com/ps5-payload-dev/sdk/releases/download/${SDK_VERSION}/ps5-payload-sdk.zip" \
    && echo "${SDK_SHA256}  /tmp/sdk.zip" | sha256sum -c - \
    && unzip -q /tmp/sdk.zip -d /opt \
    && rm /tmp/sdk.zip

ENV PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk \
    LLVM_CONFIG=/usr/bin/llvm-config-18

WORKDIR /src
