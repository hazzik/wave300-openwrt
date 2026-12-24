#!/bin/sh
# Builds the packages and the router images for OpenWrt lantiq/<subtarget>
# in Docker and copy them to bin/<subtarget>/.
#   ./build.sh xrx200|xrx200_legacy
#
# OPENWRT_MIRROR var sets the server to download the SDK and the ImageBuilder
# from (default: https://downloads.openwrt.org). Set VERSION in this file to
# snapshot to build the snapshot of OpenWrt's main branch.
set -e
cd "$(dirname "$0")"

SUBTARGET=$1
case $SUBTARGET in
  xrx200) PROFILES="tplink_vr200 tplink_vr200v" ;;
  xrx200_legacy) PROFILES=tplink_tdw8980 ;;
  *)
    echo "usage: $0 xrx200|xrx200_legacy" >&2
    exit 1 ;;
esac

VERSION=25.12.7
case $VERSION in
  snapshot) RELEASE=snapshots ;;
  *) RELEASE=releases/$VERSION ;;
esac
DOWNLOAD_URL=${OPENWRT_MIRROR:-https://downloads.openwrt.org}/$RELEASE/targets/lantiq/$SUBTARGET

# Docker downloads the SDK and the ImageBuilder again only when sha256sums
# changes. curl downloads sha256sums only when the server has a newer copy.
SUMS=.cache/$RELEASE/$SUBTARGET
mkdir -p "$SUMS"
curl -fsS -R -z "$SUMS/sha256sums" -o "$SUMS/sha256sums" "$DOWNLOAD_URL/sha256sums"

IMAGE=wave300-openwrt-build:$VERSION-$SUBTARGET
docker build --platform linux/amd64 -t "$IMAGE" \
  --build-arg DOWNLOAD_URL="$DOWNLOAD_URL" \
  --build-arg SUBTARGET="$SUBTARGET" \
  --build-context sums="$SUMS" \
  --build-context package=package --build-context dl=dl \
  docker
BUILDS=build/$VERSION-$SUBTARGET
mkdir -p "$BUILDS"
cp src/Kbuild "$BUILDS/"
docker run --rm --platform linux/amd64 -v "$PWD:/repo" -v "$PWD/dl:/sdk/dl" \
  -v "$PWD/$BUILDS:/repo/src/builds" -v "$PWD/package:/sdk/package/wave300" \
  -e PROFILES="$PROFILES" -e PACKAGES="luci kmod-ltq-wave300" "$IMAGE"
