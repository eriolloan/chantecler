#!/bin/sh
# Install the ipod6g build and the interface's fonts on the iPod, then eject it.
# Waits for the iPod to be mounted. Usage: tools/ipod6g/install.sh [--cold]
#   --cold  also drop the cover cache (/.rockbox/covers)
set -e
cd "$(dirname "$0")/../.."
MNT=${IPOD_MNT:-/run/media/$USER/IPOD}
RB=$MNT/.rockbox

until [ -d "$RB" ]; do sleep 5; done
# the device under the mount, never a guessed /dev/sda
PART=$(findmnt -n -o SOURCE --target "$MNT")
DEV=${IPOD_DEV:-/dev/$(lsblk -no pkname "$PART")}
# no plugin is built, and nothing could launch one: the scripts and
# levels the zip still carries for them stay off the device, and what
# earlier installs left goes. So does the linker's map (1.5 MB, of no
# use there: the build's symbols are kept below, on this computer)
unzip -o -q build-ipod6g/rockbox.zip -d "$MNT/" \
    -x '.rockbox/rocks/*' '.rockbox/debug/*'
rm -rf "$RB/rocks" "$RB/debug"
mkdir -p "$RB/fonts"
cp tools/ipod6g/fonts/*.fnt "$RB/fonts/"
# what the interface left as a plugin; its cover cache carries over
rm -f "$RB/metro_proto.txt"
[ -d "$RB/metro" ] && [ ! -e "$RB/covers" ] && mv "$RB/metro" "$RB/covers"
[ "$1" = "--cold" ] && rm -rf "$RB/covers"
sync
cmp build-ipod6g/rockbox.ipod "$RB/rockbox.ipod"
for f in tools/ipod6g/fonts/*.fnt; do cmp "$f" "$RB/fonts/$(basename "$f")"; done
echo INSTALL_OK
# the installed build's symbols, to read a later panic's addresses
ELF=${XDG_CACHE_HOME:-$HOME/.cache}/rockbox-ipod6g-elf
mkdir -p "$ELF"
cp build-ipod6g/rockbox.elf "$ELF/$(sed -n 's/^Version: //p' build-ipod6g/rockbox-info.txt).elf"
udisksctl unmount -b "$PART"
sleep 2
udisksctl power-off -b "$DEV"
echo EJECTED
