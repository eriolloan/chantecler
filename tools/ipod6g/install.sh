#!/bin/sh
# Install the ipod6g build and the interface's fonts on the iPod, then eject it.
# Waits for the iPod to be mounted. Usage: tools/ipod6g/install.sh [--cold]
#   --cold  also drop the cover cache (/.rockbox/covers)
set -e
cd "$(dirname "$0")/../.."
MNT=${IPOD_MNT:-/run/media/$USER/IPOD}
DEV=${IPOD_DEV:-/dev/sda}
RB=$MNT/.rockbox

until [ -d "$RB" ]; do sleep 5; done
# the boot screen's measure, while the firmware writes it
[ -f "$RB/boot_times.txt" ] && sed 's/^/BOOT_TIMES /' "$RB/boot_times.txt"
unzip -o -q build-ipod6g/rockbox.zip -d "$MNT/"
mkdir -p "$RB/fonts"
cp tools/ipod6g/fonts/*.fnt "$RB/fonts/"
# what the interface left as a plugin; its cover cache carries over
rm -f "$RB/metro_proto.txt" "$RB/rocks/apps/metro_proto.rock"
[ -d "$RB/metro" ] && [ ! -e "$RB/covers" ] && mv "$RB/metro" "$RB/covers"
[ "$1" = "--cold" ] && rm -rf "$RB/covers"
sync
cmp build-ipod6g/rockbox.ipod "$RB/rockbox.ipod"
for f in tools/ipod6g/fonts/*.fnt; do cmp "$f" "$RB/fonts/$(basename "$f")"; done
echo INSTALL_OK
udisksctl unmount -b "${DEV}1"
sleep 2
udisksctl power-off -b "$DEV"
echo EJECTED
