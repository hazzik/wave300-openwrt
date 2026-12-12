#!/bin/sh
# Unpack the radio library from the GPL tarball of the o2 HomeBox 2 (6441)
# firmware into <destination>/wireless/driver/rflib.
#   scripts/extract-vendor-files.sh <tarball> <destination>
set -e
[ -f "$1" ] && [ -d "$2" ] || { echo "usage: $0 <tarball> <destination>" >&2; exit 1; }
TARBALL=$1
DEST=$2

RFLIB=o2_IAD_6441_FW_1.01.40-GPL/dl/lq-wave-300-03.04.02.00.42.7226abd10036.rflib.wls.src.tar.bz2

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

tar -xjf "$TARBALL" -C "$TMP" --occurrence=1 "$RFLIB"
tar -xjf "$TMP/$RFLIB" -C "$DEST" --strip-components=1 --exclude='*/Makefile.in'
