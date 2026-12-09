#!/bin/bash
# Adds the tape Now Playing screen (as an optional page) to a sonix-visualiser checkout.
# Run it from the ROOT of the checkout (the folder holding sonix-player/ and sonix-packer/):
#     bash tape-alt/apply.sh            # without the display fix
#     bash tape-alt/apply.sh --display-fix   # also main.c.patch (see README)
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
[ -d sonix-player/src/gui/nowplaying ] && [ -d sonix-packer/assets/R1 ] || {
  echo "Run this from the repo root (the folder that contains sonix-player/ and sonix-packer/)."; exit 1; }

PATCHES="player.c switcher.c appearance.c popover.c coverloader.c coverloader.h"
[ "$1" = "--display-fix" ] && PATCHES="$PATCHES main.c"

echo "== Checking every patch first (nothing is changed yet) =="
FAIL=0
for p in $PATCHES; do
  if patch -p0 -F0 --dry-run -s < "$HERE/$p.patch" > /tmp/tape_patch_$p.log 2>&1; then
    echo "  ok      $p"
  else
    echo "  FAILS   $p   (log: /tmp/tape_patch_$p.log)"; FAIL=1
    python3 "$HERE/diag.py" "$HERE/$p.patch" >> /tmp/tape_patch_$p.log 2>&1 || true
  fi
done
if [ $FAIL = 1 ]; then
  echo; echo "Some patches do not fit this checkout. Nothing was changed."
  echo "Send me the lines from the FAILS logs above and I will adapt them."; exit 2
fi

echo "== Applying =="
for p in $PATCHES; do patch -p0 -F0 -s < "$HERE/$p.patch"; echo "  patched $p"; done
cp "$HERE/src/tape.c" "$HERE/src/tape.h" sonix-player/src/gui/nowplaying/
for MODEL in R1; do
  RES=sonix-packer/assets/$MODEL/usr/resource/sonix
  mkdir -p $RES/gui $RES/fonts
  cp -r "$HERE/assets/gui/tape" $RES/gui/
  cp "$HERE"/assets/fonts/tape-*.ttf $RES/fonts/
done
mkdir -p sonix-player/assets/fonts && cp "$HERE"/assets/fonts/tape-*.ttf sonix-player/assets/fonts/
for MODEL in R1 R3PII; do
  LANGDIR=sonix-packer/assets/$MODEL/usr/resource/sonix/language
  [ -d "$LANGDIR" ] && bash "$HERE/lang_add.sh" "$LANGDIR"
done
echo "== Done. Check whether the Makefile lists source files by name (add nowplaying/tape.c if so). =="
