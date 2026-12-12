FROM --platform=linux/amd64 ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      bzip2 ca-certificates file g++ gawk gcc git lbzip2 libc6-dev libncurses-dev \
      make patch perl python3 python3-setuptools rsync unzip wget zstd \
    && rm -rf /var/lib/apt/lists/*

ARG OPENWRT_MIRROR=https://downloads.openwrt.org
ARG OPENWRT_VERSION=25.12.6
ARG SUBTARGET
ARG SDK_SHA256
RUN wget -q -O /tmp/sdk.tar.zst \
      "$OPENWRT_MIRROR/releases/$OPENWRT_VERSION/targets/lantiq/$SUBTARGET/openwrt-sdk-$OPENWRT_VERSION-lantiq-${SUBTARGET}_gcc-14.3.0_musl.Linux-x86_64.tar.zst" \
    && echo "$SDK_SHA256  /tmp/sdk.tar.zst" | sha256sum -c - \
    && mkdir /sdk \
    && tar --zstd -xf /tmp/sdk.tar.zst -C /sdk --strip-components=1 \
    && rm /tmp/sdk.tar.zst
RUN cd /sdk \
    && printf '%s\n' \
        '# CONFIG_ALL is not set' \
        '# CONFIG_ALL_KMODS is not set' \
        '# CONFIG_ALL_NONSHARED is not set' > .config \
    && make defconfig

ENV SUBTARGET=$SUBTARGET WAVE300_ROOT=/repo
WORKDIR /sdk

# The packages that take files from the vendor tarball build with the image,
# so each build starts with their results.
RUN --mount=type=bind,from=package,source=wave300-vendor,target=package/wave300/wave300-vendor \
    --mount=type=bind,from=package,source=wave300-rflib,target=package/wave300/wave300-rflib \
    --mount=type=bind,from=package,source=wave300-firmware,target=package/wave300/wave300-firmware \
    --mount=type=bind,from=dl,target=dl,rw \
    make \
        package/wave300-vendor/compile \
        package/wave300-rflib/compile \
        package/wave300-firmware/compile \
        CONFIG_PACKAGE_ltq-wave300-firmware=m

COPY build-package.sh /usr/local/bin/
CMD ["build-package.sh"]
