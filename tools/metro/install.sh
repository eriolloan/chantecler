#!/bin/sh
# Install the ipod6g build and metro_proto's fonts on the iPod, then eject it.
# Waits for the iPod to be mounted. Usage: tools/metro/install.sh [--cold]
#   --cold  also drop metro_proto's cover cache (/.rockbox/metro)
set -e
cd "$(dirname "$0")/../.."
MNT=${IPOD_MNT:-/run/media/$USER/IPOD}
DEV=${IPOD_DEV:-/dev/sda}
RB=$MNT/.rockbox

until [ -d "$RB" ]; do sleep 5; done
unzip -o -q build-ipod6g/rockbox.zip -d "$MNT/"
mkdir -p "$RB/fonts"
cp tools/metro/fonts/*.fnt "$RB/fonts/"
rm -f "$RB/metro_proto.txt"
[ "$1" = "--cold" ] && rm -rf "$RB/metro"
sync
cmp build-ipod6g/apps/plugins/metro_proto.rock "$RB/rocks/apps/metro_proto.rock"
for f in tools/metro/fonts/*.fnt; do cmp "$f" "$RB/fonts/$(basename "$f")"; done
echo INSTALL_OK
udisksctl unmount -b "${DEV}1"
sleep 2
udisksctl power-off -b "$DEV"
echo EJECTED
