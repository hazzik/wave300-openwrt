#!/bin/sh
# Build the packages from the repository in /repo with the SDK in /sdk, then
# the router images for $PROFILES with $PACKAGES with the ImageBuilder in
# /imagebuilder, and copy both to /repo/bin/$SUBTARGET/.
set -e
BIN=/repo/bin/$SUBTARGET

make package/wave300/compile V=s CONFIG_PACKAGE_kmod-ltq-wave300=m \
  CONFIG_PACKAGE_ltq-wave300-firmware=m

mkdir -p "$BIN"
rm -f "$BIN"/*ltq-wave300*.[ai]pk
find bin -name '*ltq-wave300*.[ai]pk' -exec cp {} "$BIN/" \;

cp "$BIN"/*ltq-wave300*.[ai]pk /imagebuilder/packages/
for profile in $PROFILES; do
  make -C /imagebuilder image PROFILE="$profile" PACKAGES="$PACKAGES" BIN_DIR="$BIN"
done
