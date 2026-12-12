#!/bin/sh
# Build the packages for OpenWrt 25.12.6 lantiq/<subtarget> in Docker
# and copy them to bin/<subtarget>/.
#   ./build.sh xrx200|xrx200_legacy
# OPENWRT_MIRROR sets the server to download the SDK from (default:
# https://downloads.openwrt.org).
set -e
cd "$(dirname "$0")"

SUBTARGET=$1
case $SUBTARGET in
  xrx200)
    SDK_SHA256=871781bcaa1ea2fe1d3c47d80628a29983121d8682556e9aa7c8e5874b793f21 ;;
  xrx200_legacy)
    SDK_SHA256=1d65edddf40d4e8b85f41481ac4ef1aa0955509358ec2ac53db720907939af06 ;;
  *)
    echo "usage: $0 xrx200|xrx200_legacy" >&2
    exit 1 ;;
esac

IMAGE=wave300-openwrt-build:$SUBTARGET
docker build --platform linux/amd64 -t "$IMAGE" \
  ${OPENWRT_MIRROR:+--build-arg OPENWRT_MIRROR="$OPENWRT_MIRROR"} \
  --build-arg SUBTARGET="$SUBTARGET" \
  --build-arg SDK_SHA256="$SDK_SHA256" \
  --build-context package=package --build-context dl=dl \
  docker
docker run --rm --platform linux/amd64 -v "$PWD:/repo" -v "$PWD/dl:/sdk/dl" \
  -v "$PWD/package:/sdk/package/wave300" "$IMAGE"
