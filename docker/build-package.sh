#!/bin/sh
# Build packages from the repository in /repo with the SDK in /sdk
# and copy them to /repo/bin/$SUBTARGET/.
set -e
cd /sdk

make package/wave300/compile V=s CONFIG_PACKAGE_kmod-ltq-wave300=m \
  CONFIG_PACKAGE_ltq-wave300-firmware=m

mkdir -p "/repo/bin/$SUBTARGET"
find bin -name '*ltq-wave300*.apk' -exec cp {} "/repo/bin/$SUBTARGET/" \;
