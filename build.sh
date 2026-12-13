#!/bin/sh
# Builds the packages and the router images for OpenWrt lantiq/<subtarget>
# in Docker and copy them to bin/<subtarget>/.
#   ./build.sh xrx200|xrx200_legacy
#
# OPENWRT_MIRROR var sets the server to download the SDK and the ImageBuilder
# from (default: https://downloads.openwrt.org).
set -e
cd "$(dirname "$0")"

SUBTARGET=$1
case $SUBTARGET in
  xrx200)
    SDK_SHA256=871781bcaa1ea2fe1d3c47d80628a29983121d8682556e9aa7c8e5874b793f21
    IMAGEBUILDER_SHA256=77ae2512525676e777b6bafedff56c16d6e209aab0d163c3b9c0ab8146b964a2
    PROFILES="tplink_vr200 tplink_vr200v" ;;
  xrx200_legacy)
    SDK_SHA256=1d65edddf40d4e8b85f41481ac4ef1aa0955509358ec2ac53db720907939af06
    IMAGEBUILDER_SHA256=fc8415b5e674a9cb2afc5dde1c253d363367352ea445115ca38b49b79c3a836c
    PROFILES=tplink_tdw8980 ;;
  *)
    echo "usage: $0 xrx200|xrx200_legacy" >&2
    exit 1 ;;
esac

IMAGE=wave300-openwrt-build:$SUBTARGET
docker build --platform linux/amd64 -t "$IMAGE" \
  ${OPENWRT_MIRROR:+--build-arg OPENWRT_MIRROR="$OPENWRT_MIRROR"} \
  --build-arg SUBTARGET="$SUBTARGET" \
  --build-arg SDK_SHA256="$SDK_SHA256" \
  --build-arg IMAGEBUILDER_SHA256="$IMAGEBUILDER_SHA256" \
  --build-context package=package --build-context dl=dl \
  docker
docker run --rm --platform linux/amd64 -v "$PWD:/repo" -v "$PWD/dl:/sdk/dl" \
  -v "$PWD/package:/sdk/package/wave300" \
  -e PROFILES="$PROFILES" -e PACKAGES="luci kmod-ltq-wave300" "$IMAGE"
