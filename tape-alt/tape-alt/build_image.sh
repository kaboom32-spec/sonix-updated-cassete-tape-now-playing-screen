#!/bin/bash
# Turns the freshly built player + the tape files into a flashable r1.upt, on top of an
# existing Sonix .upt (everything else in it stays exactly as it was).
# Run from the repo root, after `make target`:   bash tape-alt/build_image.sh work/base.upt
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
BASE="${1:-work/base.upt}"
W=work
RES=$W/root/usr/resource/sonix

BIN=$(find . -name sonix_player -type f -newer "$HERE/apply.sh" -not -path './work/*' 2>/dev/null | head -1)
[ -n "$BIN" ] || { echo "ERROR: no freshly built sonix_player found. Did 'make target' finish?"; exit 1; }
echo "== New player: $BIN"; file "$BIN"
file "$BIN" | grep -q MIPS || { echo "ERROR: that is not a MIPS binary"; exit 1; }

rm -rf $W/root $W/pkg $W/new.squashfs out; mkdir -p out
echo "== Unpacking the base"
python3 "$HERE/repack_upt.py" unpack "$BASE" $W
sudo unsquashfs -no-progress -f -d $W/root $W/rootfs.squashfs > /dev/null
echo "-- base system-info:"; cat $RES/components/system-info.json; echo

echo "== Adding the player and the tape"
sudo install -m 755 "$BIN" $W/root/usr/bin/sonix_player
sudo mkdir -p $RES/gui $RES/fonts
sudo cp -r "$HERE/assets/gui/tape" $RES/gui/
sudo cp "$HERE"/assets/fonts/tape-*.ttf $RES/fonts/
sudo bash "$HERE/lang_add.sh" $RES/language
sudo chown -R 0:0 $RES/gui/tape $RES/fonts/tape-*.ttf
sudo chmod -R a+rX $RES/gui/tape
sudo chmod 644 $RES/fonts/tape-*.ttf

echo "== Packing the root filesystem"
sudo mksquashfs $W/root $W/new.squashfs -comp lzo -b 131072 -noappend -no-progress > /dev/null
sudo chown "$(id -u):$(id -g)" $W/new.squashfs
OLD=$(stat -c %s $W/rootfs.squashfs); NEW=$(stat -c %s $W/new.squashfs)
echo "rootfs: $OLD bytes before, $NEW bytes now"
[ "$NEW" -lt 52000000 ] || { echo "ERROR: rootfs is larger than any Sonix image so far; stopping so it cannot brick anything"; exit 1; }
unsquashfs -l $W/new.squashfs | grep -c "gui/tape/" | sed 's/^/tape files in image: /'

echo "== Building the .upt"
python3 "$HERE/repack_upt.py" package $W $W/new.squashfs $W/pkg
genisoimage -quiet -r -V CDROM -o out/r1.upt $W/pkg
python3 "$HERE/repack_upt.py" verify out/r1.upt
ls -l out/r1.upt
