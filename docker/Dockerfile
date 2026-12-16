FROM --platform=linux/amd64 ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      bzip2 ca-certificates file g++ gawk gcc git lbzip2 libc6-dev libncurses-dev \
      make patch perl python3 python3-setuptools rsync unzip wget zstd \
    && rm -rf /var/lib/apt/lists/*

ARG DOWNLOAD_URL
ARG SUBTARGET

# Take the file names of the SDK and the ImageBuilder from the release's
# sha256sums, and check each download against its hash there. The SDK's name
# holds the gcc version. Docker runs the steps after this COPY again when the
# file's content changes.
COPY --from=sums sha256sums /tmp/sha256sums
RUN cd /tmp \
    && f=$(grep -o 'openwrt-sdk-.*\.tar\.zst$' sha256sums) \
    && wget -q "$DOWNLOAD_URL/$f" \
    && grep " \*$f\$" sha256sums | sha256sum -c - \
    && mkdir /sdk \
    && tar --zstd -xf "$f" -C /sdk --strip-components=1 \
    && rm "$f"

RUN cd /sdk \
    && printf '%s\n' \
        '# CONFIG_ALL is not set' \
        '# CONFIG_ALL_KMODS is not set' \
        '# CONFIG_ALL_NONSHARED is not set' > .config \
    && ./scripts/feeds update base \
    && ./scripts/feeds install kmod-cfg80211 \
    && make defconfig

# cfg80211 for the driver: OpenWrt's mac80211 package builds kmod-cfg80211
# from backports. The SDK's Config-build.in selects every module of that
# package, so the command line turns them off except kmod-cfg80211 and
# kmod-mac80211: with both, cfg80211.ko is the same as the release's.
# make -j fails without V=s ("read jobs pipe: Bad file descriptor").
RUN cd /sdk \
    && make -j$(nproc) V=s package/mac80211/compile NO_DEPS=1 \
        $(sed -n 's/^package-\$(CONFIG_PACKAGE_\(kmod-[^)]*\)) += feeds\/base\/mac80211$/CONFIG_PACKAGE_\1=/p' tmp/.packagedeps \
          | grep -vE '^CONFIG_PACKAGE_kmod-(cfg|mac)80211=$') \
    && rm -rf dl/*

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

RUN cd /tmp \
    && f=$(grep -o 'openwrt-imagebuilder-.*\.tar\.zst$' sha256sums) \
    && wget -q "$DOWNLOAD_URL/$f" \
    && grep " \*$f\$" sha256sums | sha256sum -c - \
    && mkdir /imagebuilder \
    && tar --zstd -xf "$f" -C /imagebuilder --strip-components=1 \
    && rm "$f" sha256sums

# Temporary: OpenWrt's fix 2781973f ("imagebuilder: fix parsing ABI for apk
# packages"), not in the 25.12.6 ImageBuilder. Package lists whose packages
# carry several tags make it fail with "openwrt:section (no such package)".
# Remove it once OpenWrt rebuilds the lists with its revert 2fa1fee6, which
# drops the extra tags.
RUN f=/imagebuilder/Makefile; \
    if grep -q "grep openwrt:abiversion | awk" $f; then \
      sed -i 's#grep openwrt:abiversion | awk -F= '\''{print $$2; exit}'\''#tr '\'' '\'' '\''\\n'\'' | grep '\''^openwrt:abiversion='\'' | cut -d= -f2#' $f \
      && grep -q "cut -d= -f2" $f; \
    fi

COPY build.sh /usr/local/bin/
CMD ["build.sh"]
