#ifndef TAPE_H
#define TAPE_H

// ---------------------------------------------------------------------------
// Tape: the cassette Now Playing screen
//
// A clear cassette shell turned on its side, the album cover printed on its
// label, the reels turning while it plays and the tape moving from one to the
// other as the track goes. Ten lines in the tape window are the scrub bar.
// The tape is the controls (see tape.c); the lyrics and the menu come up as
// panels over it.
//
// It is laid over the stock player rather than replacing it: everything the
// player already does -- the queue, the polling, the cover loader, the lyrics
// loading, the gestures -- carries on underneath; this reads from it and calls
// into it.
//
// The art is loaded from SONIX_RESOURCE_DIR/gui/tape/ and the fonts from
// SONIX_RESOURCE_DIR/fonts/. When any of it is missing the tape never comes up
// and the stock page stays.
// ---------------------------------------------------------------------------

#include <stdbool.h>
#include <stdint.h>

#include "lvgl/lvgl.h"

#include "src/gui/nowplaying/cover.h"
#include "src/gui/shell/popover.h"
#include "src/system/library/lyrics.h"

// What the tape asks the player to do. Filled in by player.c.
typedef struct {
	void (*play_pause)(void);
	void (*prev)(void);
	void (*next)(void);
	void (*menu)(lv_obj_t *anchor);
	void (*lyrics)(void);		 // the lyrics key: open (or offer) / close
	void (*seek)(double secs);	 // the scrub lines, on release; a tapped lyric
	void (*modes_changed)(void); // shuffle or repeat changed here
	void (*resync)(void);		 // the tape was just switched on: push the track, cover, progress and state again
} tape_actions_t;

// Builds the screen on `parent` (the player sheet), above everything already
// on it. `stock` are the stock page's objects hidden under the tape,
// NULL-terminated. False when the art could not be loaded: nothing was built.
bool tape_init(lv_obj_t *parent, int w, int h, const tape_actions_t *actions, lv_obj_t *const *stock);

bool tape_ready(void);

// Settings > Appearance > "Tape Now Playing": the tape as an alternative to the
// stock Now Playing page. Off by default; saved; takes effect at once. While it
// is off nothing of the tape is built (no art or fonts in memory).
bool tape_enabled(void);
void tape_set_enabled(bool on);

// Settings > Appearance > "Tape key row": the tape drawn smaller with a row of
// five keys under it, as well as the keys on the tape. Saved; takes effect at once.
bool tape_key_row(void);
void tape_set_key_row(bool on);
bool tape_shown(void);

// The track changed: the texts on the label. `index`/`count` the track number
// (0 when unknown), `live` a stream.
void tape_set_track(const char *title, const char *artist, const char *album, int index, int count, bool live);

// The file the player is now on, given before tape_set_track(): when the tape
// has its cover ready already (the next track, made while the last one played,
// or the last one, kept), the label changes colour and picture with the title,
// instead of when the player's own decode arrives.
void tape_track_file(const char *path);

// The cover arrived (NULL: none). `tone` its colour as 0xRRGGBB, 0 for none:
// the shell's tint, the "A" and the lit keys.
void tape_set_cover(const cover_image_t *cover, uint32_t tone);

// Where the track is, in seconds.
void tape_set_progress(double position, double total);

void tape_set_playing(bool playing);

// Shuffle or repeat changed somewhere else: repaint the two keys.
void tape_modes_refresh(void);

// The lyrics over the tape.
void tape_lyrics_show(bool on);
bool tape_lyrics_shown(void);
// The words to show: NULL while they are being read; a count of 0 for none.
// Copied: the caller keeps its own.
void tape_lyrics_set(const lyrics_t *lyrics);
// The line being sung (-1 before the first), from the smooth position.
void tape_lyrics_follow(int line);

// The menu over the tape. popover_show() offers each menu to the tape first:
// one asked for by the tape's own menu key is shown over the tape instead
// (true), anything else goes to the popover (false).
bool tape_menu_take(lv_obj_t *anchor, const popover_item_t *items, int count);
void tape_menu_close(void);
bool tape_menu_shown(void);

#endif /* TAPE_H */
