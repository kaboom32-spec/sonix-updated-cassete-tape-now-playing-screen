# Tape Now Playing as an alternate screen (for sonix-visualiser / r1__9)

The tape from `r1__10`, added as a Now Playing page you can switch on:
**Settings > Appearance > Tape Now Playing** (off by default; the stock page stays
until you turn it on). "Tape key row" is the tape's own layout option.

Not compiled or tested on a device: it was written without the fork's source in front
of me, so the first build may show small errors to fix.

## Use
From the root of your checkout (the folder with `sonix-player/` and `sonix-packer/`):

    bash tape-alt/apply.sh

It checks every patch first and changes nothing if one does not fit. `main.c.patch` (a
display-flush change that fixes a black-square flicker) is left out unless you pass
`--display-fix`; it affects every screen, so add it only if the tape flickers.

## What changed against the original tape files
- `src/tape.c`, `src/tape.h`: `tape_enabled()` / `tape_set_enabled()` and a `resync`
  action. While off, nothing of the tape is built (no art or fonts in memory).
- `appearance.c.patch`: the "Tape Now Playing" toggle.
- `player.c.patch`: `tape_resync()`, run when the tape is switched on.
- `lang_add.sh`: adds the `appearance_tape` text (English) to every language file.
