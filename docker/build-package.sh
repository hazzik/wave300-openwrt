#!/bin/sh
# Build the driver package from the repository in /repo with the SDK in /sdk
# and copy it to /repo/bin/$SUBTARGET/.
set -e
cd /sdk

make package/wave300/compile V=s CONFIG_PACKAGE_kmod-ltq-wave300=m

mkdir -p "/repo/bin/$SUBTARGET"
find bin -name 'kmod-ltq-wave300*.apk' -exec cp {} "/repo/bin/$SUBTARGET/" \;
