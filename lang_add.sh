#!/bin/bash
# lang_add.sh LANGDIR: the tape settings' words, added to every language file
# (English text; skips a file that already has the key)
for f in "$1"/*.ini; do
  grep -q '^appearance_tape ' "$f" || printf '\nappearance_tape = Tape Now Playing\n' >> "$f"
  grep -q '^appearance_tape_keys ' "$f" || printf '\nappearance_tape_keys = Tape key row\nappearance_tape_keys_note = A row of keys under a smaller tape, as well as the controls on the tape itself.\n' >> "$f"
done
