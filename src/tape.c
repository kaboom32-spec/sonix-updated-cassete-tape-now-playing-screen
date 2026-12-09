// Tape: the cassette Now Playing screen. See tape.h.
//
// Geometry
//
// The screen is the "Tape v10" board, drawn at the R1's own 480x800 and held on
// its side: the tape fills the screen, with no status line -- the time and the
// battery are printed on the title strip beside the album. The tape is the
// controls: the top reel skips on, the bottom one back, the whole title strip
// plays and pauses, and the artist strip carries shuffle, lyrics, the menu and
// repeat as icons. Ten short lines between the reels are the place in the
// track, a tenth each. The menu opens as a panel over the tape, like the words.
// With "Tape key row" on (Settings > Appearance) the tape is drawn smaller and
// the v7A row of five keys runs along the bottom as well.
//
// The tape group was designed at 480x720 ("Tape v4"); each layout scales it by
// S about the shell's top-left and puts it at (SHELL_X, SHELL_Y). Every tape
// position below is a design position put through dx()/dy(). prep_assets.py
// makes each layout's art; the numbers in LAYOUTS have to agree with it. Every tape position below is a
// design position put through dx()/dy(), so the numbers can be checked against
// the boards. prep_assets.py makes the art at the same scale; the constants
// marked (asset) have to agree with it.
//
// Layers, bottom to top -- the design's own order:
//
//   base        black, the shell tinted to the cover (multiply), gloss (screen).
//               One 480x800 RGB565 picture, made again when the tint changes.
//   discs       the tape wound on each hub, drawn when its radius moves.
//   hubs        the hub art, untinted, turned by the display
//               as it draws -- to the exact angle, every refresh.
//   label       the cover cut to the label's shape, the title strip printed on
//               it, the gloss over it and its shadow under it, turned on its
//               side. Made once per track. Its window is see-through.
//   strip       the artist strip with its four icons, made once per track;
//               only the clock's few characters are pasted in each second.
//   window      the gloss over what shows through the label's window, added.
//   scrub       ten lines between the reels: the place in the track.
//   lyrics      a dark panel over the tape, when asked for; the menu likewise.
//   keys        the row of five keys, with the key row on.

#include "tape.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lvgl/lvgl.h"
#include "lvgl/src/misc/cache/instance/lv_image_cache.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/switcher.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/core/respath.h"
#include "src/system/device/clock.h"
#include "src/system/device/power.h"
#include "src/system/image/stb_image_decl.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playlist.h"

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------

typedef struct {
	const char *dir; // its art, under TAPE_DIR
	float s;
	int shell_x, shell_y, shell_w, shell_h;
	int label_w, label_h, label_x, label_y;
	int hub, disc;
	bool row; // the row of five keys under the tape
} layout_t;

// (asset) every number here, for each layout.
static const layout_t LAYOUTS[2] = {
	// v10: the tape alone, 790 tall, the whole screen but a few pixels
	{"full", 790.0f / 634.0f, 3, 5, 474, 790, 710, 305, 53, 40, 134, 276, false},
	// v7A: smaller, the key row under it
	{"row", 700.0f / 634.0f, 30, 15, 420, 700, 630, 271, 74, 46, 119, 244, true},
};
static const layout_t *L = &LAYOUTS[0];
#define S (L->s)
#define SHELL_X (L->shell_x)
#define SHELL_Y (L->shell_y)
#define SHELL_W (L->shell_w)
#define SHELL_H (L->shell_h)
#define DESIGN_SHELL_X 49.8f
#define DESIGN_SHELL_Y 26.0f

static float dx(float x) { return SHELL_X + (x - DESIGN_SHELL_X) * S; }
static float dy(float y) { return SHELL_Y + (y - DESIGN_SHELL_Y) * S; }

// The label: 605x260 in the design, scaled by 0.9421 and turned -90 degrees
// about its top-left, which the design then puts at (89.8, 624.4). In here it
// is drawn the right way up first, LABEL_W along its length (u) and LABEL_H
// across (v), at F device pixels to a design label pixel, then turned.
#define F (0.9421f * S)
#define LABEL_W (L->label_w)
#define LABEL_H (L->label_h)
#define LABEL_X (L->label_x) // where the turned label's top-left lands
#define LABEL_Y (L->label_y)
#define SHADOW_M 8 // the shadow's margin round it (asset)

// The hubs and the tape wound on them.
#define HUB (L->hub)
#define SPIN_MS 3000 // one turn, as in the design
#define R_MIN (56.0f * S)
#define R_MAX (106.0f * S)
#define DISC (L->disc) // the disc's square, room for R_MAX and its edge

// The strips printed on the label, in design label pixels.
#define TITLE_STRIP_L 22.0f
#define TITLE_STRIP_T 10.0f
#define TITLE_STRIP_H 54.0f
#define ARTIST_STRIP_L 44.0f // from the label's start
#define ARTIST_STRIP_R 32.0f // from its end
#define ARTIST_STRIP_T 216.0f
#define ARTIST_STRIP_H 34.0f
#define STRIP_PAD 12.0f

// The scrub lines, in design tape pixels: the gap between the reels is 94 px
// at every point in the track (the two radii always add up to the same), and
// these sit in it. Ten short lines, each a tenth of the track, white once
// played and grey before: held sideways they stand side by side, filling from
// the left (the lowest on the portrait screen).
#define SCRUB_DX 168.0f
#define SCRUB_DY 296.0f
#define SCRUB_DW 116.0f
#define SCRUB_DH 88.0f
#define LINES 10
#define LINE_DLEN 32.0f
#define LINE_DTHICK 2.0f
#define LINE_DGAP 8.0f
#define LINE_DCX 225.7f // the stack's centre
#define LINE_DCY 339.4f
#define LINE_PLAYED 0xFFFFFF
#define LINE_TO_COME 0x9A9A9A

// The row of keys under the tape, in screen pixels (the v7A board).
#define ROW_H 58
#define ROW_SIDE 12
#define ROW_BOTTOM 6
#define TICK_HIT 48 // a key printed on the label takes presses this wide, whatever its print
#define REEL_HIT 82.0f // design px: the round touch area of each reel

// A tape pack is drawn again when its radius has moved this far.
#define DISC_STEP 0.5f

#define TINT_STRENGTH 0.5f
#define WINDOW_GLOSS 0.85f // screen over dark reels, done as an add: a touch less

#define ORANGE 0xFF6B2C // the accent when there is no cover to take one from
#define CREAM 0xF4EFE3
#define INK 0x1E1B22
#define INK_DIM 0x4A4550
#define KEY_DIM 0xEBEBEE

#define TAPE_DIR SONIX_RESOURCE_DIR "/gui/tape"
#ifdef HOST_BUILD
#define TAPE_FONT_DIR "assets/fonts"
#else
#define TAPE_FONT_DIR SONIX_RESOURCE_DIR "/fonts"
#endif

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

static bool ready;
static bool shown;
static tape_actions_t act;
static lv_obj_t *stock_objs[8];
static int screen_w, screen_h;

// Art, as loaded.
static uint8_t *shell_rgb; // SHELL_W x SHELL_H, over black
static uint8_t *gloss_rgb; // the screen layer's contribution, same size
static uint8_t *mask_a;	   // LABEL_H x LABEL_W, already turned
static uint8_t *shadow_a;  // (LABEL_H + 2M) x (LABEL_W + 2M)
static uint8_t *hub_rgba;  // HUB x HUB, as drawn

typedef struct {
	lv_image_dsc_t dsc;
	uint8_t *buf;
} pic_t;

static pic_t pic_base;	 // RGB565, the screen
static pic_t pic_label;	 // RGB565A8, the label and its shadow
static pic_t pic_strip;	 // RGB565, the artist strip
static pic_t pic_window; // RGB565, added
static pic_t pic_disc[2]; // RGB565A8
static pic_t pic_hub;	 // ARGB8888, tinted; both reels show it, turned

// The row's and the lyrics panel's icons (shared), then those printed on the
// label, drawn at each layout's own size (in its folder).
enum {
	IC_SHUFFLE, IC_REPEAT, IC_REPEAT1, IC_PREV, IC_PLAY, IC_PAUSE, IC_NEXT, IC_CLOSE,
	IL_PLAY, IL_PAUSE, IL_SHUFFLE, IL_REPEAT, IL_REPEAT1, IL_LYRICS, IL_MORE, IC_COUNT
};
#define IC_FIRST_LABEL IL_PLAY
static const char *const ICON_FILES[IC_COUNT] = {"ic-shuffle", "ic-repeat", "ic-repeat1", "ic-prev", "ic-play",
												 "ic-pause",   "ic-next",	"ic-close",	  "lp-play", "lp-pause",
												 "ls-shuffle", "ls-repeat", "ls-repeat1", "ls-lyrics", "ls-more"};
static pic_t icons[IC_COUNT];

static lv_font_t *font_a, *font_title, *font_mono_s, *font_artist, *font_mono;
static lv_font_t *font_lyr_now, *font_lyr, *font_lyr_head, *font_menu;

// Objects.
static lv_obj_t *root;
static int root_index; // its place among the sheet's children
static lv_obj_t *img_base, *img_disc[2], *img_hub[2], *img_label, *img_strip, *img_window;
static lv_obj_t *scrub, *line_obj[LINES];
// The five keys in the row (with the key row on), then the touch areas of what
// is printed on the label and of the reels (no icon of their own).
enum { K_SHUFFLE, K_PREV, K_PLAY, K_NEXT, K_REPEAT, K_LYRICS, K_MENU, K_PLAY_L, K_SHUF_L, K_REP_L, K_NEXT_R, K_PREV_R, K_COUNT };
static lv_obj_t *key_icon[K_COUNT];
static lv_obj_t *key_btn[K_COUNT];

// The stage the printed strips are laid out on before they are photographed.
static lv_obj_t *stage, *title_strip, *play_sq, *play_ic, *lbl_title, *lbl_album, *lbl_index;
static lv_obj_t *lbl_batt, *lbl_clock; // beside the album, where the status line's were
static lv_obj_t *shuf_l, *shuf_ic, *rep_l, *rep_ic, *lyr_l, *lyr_ic, *menu_l, *menu_ic;
static lv_obj_t *artist_strip, *lbl_artist, *lbl_time;

// The clock's characters, each drawn once on the cream of the strip (RGB888,
// glyph_w x glyph_h, the right way up), pasted in when the time changes.
#define GLYPHS "0123456789:/ LIVE"
#define TIME_CHARS 13 // "88:88 / 88:88"
static uint8_t *glyph_px[sizeof(GLYPHS) - 1];
static uint8_t *time_buf;
static int glyph_w, glyph_h;
static int title_strip_w, title_strip_h, title_strip_x, title_strip_y;
static int strip_u0, strip_u1, strip_v0, strip_v1; // the artist strip, label pixels

// The lyrics panel.
static lv_obj_t *lyr_panel, *lyr_head, *lyr_dot, *lyr_view, *lyr_note, *lyr_bar_fill;
static bool lyr_open;
static bool lyr_synced;
static int32_t *lyr_ms; // each line's time, a copy
static int lyr_count;
static int lyr_lit = -2;
static uint32_t lyr_user_until; // a finger scrolled the column: leave it be until then

// The menu over the tape: the player's own entries, down the middle.
#define MENU_MAX 8
static lv_obj_t *menu_panel, *menu_head, *menu_dot, *menu_list;
static bool menu_open;
static popover_item_t menu_items[MENU_MAX];
static int menu_count;

// Work buffer for the label drawn the right way up: LABEL_W x LABEL_H, RGB888.
static uint8_t *lab;

// What is on it.
static uint8_t tint_r = 255, tint_g = 255, tint_b = 255; // the multiply factors' colour
static float tint_amt;
static uint32_t tone; // the cover's colour, 0 for none
static const cover_image_t *cover_now; // &cover_copy, or NULL
static cover_image_t cover_copy;		// the player frees its own at the next track
static size_t cover_copy_size;
static bool playing;
static bool live;
static double pos_now, total_now;
static bool scrubbing;
static float scrub_p;
static float r_drawn[2] = {-1, -1};
static char time_text[32];
static int32_t spin_angle;	   // 0.1 degree, where the reels were left
static uint32_t spin_since;	   // tick the turning (re)started from spin_angle
static bool spinning;
static lv_timer_t *spin_timer, *status_timer;
static char clock_text[16], batt_text[8]; // as printed on the title strip

static float shown_progress(void);
static char last_title[256], last_artist[256], last_album[256], last_index[24];
static void label_keys_paint(void);
static void label_to_screen(lv_obj_t *obj, lv_area_t *out);
static void hit_place(lv_obj_t *printed, lv_obj_t *hit);
static void tape_set_track_raw(const char *title, const char *artist, const char *upper, const char *idx, bool is_live);
static void compose_strip(void);
static void lyrics_paint(void);

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

static inline uint16_t pack565(int r, int g, int b) {
	return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline void unpack565(uint16_t c, int *r, int *g, int *b) {
	int r5 = (c >> 11) & 0x1F, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
	*r = (r5 << 3) | (r5 >> 2);
	*g = (g6 << 2) | (g6 >> 4);
	*b = (b5 << 3) | (b5 >> 2);
}

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// a + g * (1 - a): the screen blend, all in 0..255.
static inline int screen_add(int a, int g) { return a + g * (255 - a) / 255; }

static bool pic_alloc(pic_t *p, int w, int h, lv_color_format_t cf) {
	int bpp = cf == LV_COLOR_FORMAT_RGB565A8 ? 3 : (cf == LV_COLOR_FORMAT_A8 ? 1 : (cf == LV_COLOR_FORMAT_ARGB8888 ? 4 : 2));
	size_t size = (size_t)w * h * bpp;
	p->buf = calloc(1, size);
	if (!p->buf) {
		return false;
	}
	memset(&p->dsc, 0, sizeof(p->dsc));
	p->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
	p->dsc.header.cf = cf;
	p->dsc.header.w = (uint32_t)w;
	p->dsc.header.h = (uint32_t)h;
	p->dsc.header.stride = (uint32_t)w * (cf == LV_COLOR_FORMAT_A8 ? 1 : (cf == LV_COLOR_FORMAT_ARGB8888 ? 4 : 2));
	p->dsc.data_size = (uint32_t)size;
	p->dsc.data = p->buf;
	return true;
}

// The picture's pixels have changed under the same descriptor.
static void pic_changed(pic_t *p, lv_obj_t *img) {
	lv_image_cache_drop(&p->dsc);
	if (img) {
		lv_obj_invalidate(img);
	}
}

static uint8_t *load_png(const char *name, int want_comps, int *w, int *h) {
	char path[256];
	// The shell, the label's shape, the hub and the label's own icons are drawn
	// for each layout; the row's icons are shared.
	bool shared = !strncmp(name, "ic-", 3);
	if (shared) {
		snprintf(path, sizeof(path), TAPE_DIR "/%s.png", name);
	} else {
		snprintf(path, sizeof(path), TAPE_DIR "/%s/%s.png", L->dir, name);
	}
	uint8_t *px = NULL;
	FILE *f = fopen(path, "rb");
	if (f) {
		fseek(f, 0, SEEK_END);
		long size = ftell(f);
		fseek(f, 0, SEEK_SET);
		uint8_t *file = size > 0 ? malloc((size_t)size) : NULL;
		if (file && fread(file, 1, (size_t)size, f) == (size_t)size) {
			int n = 0;
			px = stbi_load_from_memory(file, (int)size, w, h, &n, want_comps);
		}
		free(file);
		fclose(f);
	}
	if (!px) {
		fprintf(stderr, "tape: %s could not be read\n", path);
	}
	return px;
}

static lv_font_t *load_font(const char *file, int size, const lv_font_t *fallback) {
	char path[256];
	snprintf(path, sizeof(path), TAPE_FONT_DIR "/%s", file);
	lv_font_t *font =
		lv_freetype_font_create(path, LV_FREETYPE_FONT_RENDER_MODE_BITMAP, (uint32_t)size, LV_FREETYPE_FONT_STYLE_NORMAL);
	if (!font) {
		fprintf(stderr, "tape: font %s could not be opened\n", path);
		return NULL;
	}
	// Titles in scripts these faces do not carry fall through to the UI's.
	font->fallback = fallback;
	return font;
}

static void fmt_time(char *out, size_t size, double secs) {
	if (secs < 0 || secs != secs) {
		secs = 0;
	}
	long s = (long)secs;
	if (s >= 3600) {
		snprintf(out, size, "%ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
	} else {
		snprintf(out, size, "%ld:%02ld", s / 60, s % 60);
	}
}

// ---------------------------------------------------------------------------
// The base: shell, tinted, glossed
// ---------------------------------------------------------------------------

static void tint_factor(int *fr, int *fg, int *fb) {
	// multiply at strength a: c * (1 - a + a * t)
	*fr = (int)(255 * (1 - tint_amt) + tint_amt * tint_r + 0.5f);
	*fg = (int)(255 * (1 - tint_amt) + tint_amt * tint_g + 0.5f);
	*fb = (int)(255 * (1 - tint_amt) + tint_amt * tint_b + 0.5f);
}

static void compose_base(void) {
	uint16_t *px = (uint16_t *)pic_base.buf;
	memset(px, 0, (size_t)screen_w * screen_h * 2);
	int fr, fg, fb;
	tint_factor(&fr, &fg, &fb);
	for (int y = 0; y < SHELL_H; y++) {
		int sy = SHELL_Y + y;
		if (sy < 0 || sy >= screen_h) {
			continue;
		}
		const uint8_t *s = shell_rgb + (size_t)y * SHELL_W * 3;
		const uint8_t *g = gloss_rgb + (size_t)y * SHELL_W * 3;
		uint16_t *d = px + (size_t)sy * screen_w + SHELL_X;
		for (int x = 0; x < SHELL_W; x++, s += 3, g += 3) {
			int r = s[0] * fr / 255, gg = s[1] * fg / 255, b = s[2] * fb / 255;
			d[x] = pack565(screen_add(r, g[0]), screen_add(gg, g[1]), screen_add(b, g[2]));
		}
	}
	pic_changed(&pic_base, img_base);
}

// ---------------------------------------------------------------------------
// The reels
// ---------------------------------------------------------------------------

// The tape wound on a hub: 1 px rings of two browns, a soft highlight up and
// to the left, an inset shadow at the edge and a faint dark ring round it --
// the design's radial gradients, worked per pixel. Tinted like the shell,
// since the tint layer lies over the reels as well.
// Per-pixel tables, made once: the distance of each pixel of the disc square
// from its centre (1/16 px), which brown ring it is in, the inset shadow by
// depth, and a square root by ratio. A pack drawn again is then integer work.
static uint16_t *disc_d16;
static uint8_t *disc_dark;
#define SHADOW_N 1024
static uint8_t shadow_lut[SHADOW_N]; // by depth in 1/16 px: the inset shadow, 0..256 -> 0..255
static uint16_t sqrt_lut[1025];		 // sqrt(q / 1024) * 256

static bool disc_tables(void) {
	if (disc_d16) {
		return true;
	}
	disc_d16 = malloc((size_t)DISC * DISC * sizeof(uint16_t));
	disc_dark = malloc((size_t)DISC * DISC);
	if (!disc_d16 || !disc_dark) {
		return false;
	}
	const float c = DISC / 2.0f;
	for (int y = 0; y < DISC; y++) {
		for (int x = 0; x < DISC; x++) {
			float px = x + 0.5f - c, py = y + 0.5f - c;
			float d = sqrtf(px * px + py * py);
			disc_d16[y * DISC + x] = (uint16_t)(d * 16 + 0.5f);
			disc_dark[y * DISC + x] = ((int)floorf(d / S)) % 2 == 0;
		}
	}
	const float sigma = 3.0f * S;
	for (int e = 0; e < SHADOW_N; e++) {
		float sa = 0.8f * 0.5f * erfcf((e / 16.0f) / (sigma * 1.41421f));
		shadow_lut[e] = (uint8_t)(sa * 255 + 0.5f);
	}
	for (int q = 0; q <= 1024; q++) {
		sqrt_lut[q] = (uint16_t)(sqrtf(q / 1024.0f) * 256 + 0.5f);
	}
	return true;
}

// The tape wound on a hub: 1 px rings of two browns, a soft highlight up and
// to the left, an inset shadow at the edge and a faint dark ring round it --
// the design's radial gradients. Tinted like the shell, since the tint layer
// lies over the reels as well.
static void draw_disc(int k, float r) {
	if (!disc_tables()) {
		return;
	}
	pic_t *p = &pic_disc[k];
	uint16_t *col = (uint16_t *)p->buf;
	uint8_t *alpha = p->buf + (size_t)DISC * DISC * 2;
	int fr, fg, fb;
	tint_factor(&fr, &fg, &fb);
	const int c16 = DISC * 8; // the centre, 1/16 px
	const int r16 = (int)(r * 16 + 0.5f);
	const int ring16 = (int)(S * 16 + 0.5f);
	const int limit16 = r16 + ring16 + 8;
	const int hx16 = c16 + (int)((-r + 0.76f * r) * 16), hy16 = c16 + (int)((-r + 0.64f * r) * 16);
	const int hr16 = (int)(0.773f * r * 16);
	const int64_t hr2 = (int64_t)hr16 * hr16;
	for (int y = 0; y < DISC; y++) {
		const int y16 = y * 16 + 8;
		const int64_t dyh = y16 - hy16;
		for (int x = 0; x < DISC; x++) {
			const size_t i = (size_t)y * DISC + x;
			const int d16 = disc_d16[i];
			if (d16 >= limit16) {
				col[i] = 0;
				alpha[i] = 0;
				continue;
			}
			int cov = r16 - d16 + 8; // coverage of the pack, 0..256
			cov = cov < 0 ? 0 : (cov > 16 ? 256 : cov * 16);
			int rc = r16 + ring16 - d16 + 8; // of pack and ring together
			rc = rc < 0 ? 0 : (rc > 16 ? 256 : rc * 16);
			int ring = rc - cov;
			int ra = 90 * (ring < 0 ? 0 : ring) / 256; // the ring at 35%
			int a = cov + ra * (256 - cov) / 256;
			if (a <= 0) {
				col[i] = 0;
				alpha[i] = 0;
				continue;
			}
			int cr = 0, cg = 0, cb = 0;
			if (cov > 0) {
				bool dark = disc_dark[i];
				cr = dark ? 0x2c : 0x38;
				cg = dark ? 0x1b : 0x23;
				cb = dark ? 0x13 : 0x19;
				const int64_t dxh = x * 16 + 8 - hx16;
				int64_t q = hr2 > 0 ? (dxh * dxh + dyh * dyh) * 1024 / hr2 : 1024;
				if (q < 1024) {
					int ha = 41 * (256 - sqrt_lut[q]) / 256; // 16% at the centre of the highlight
					cr += (255 - cr) * ha / 256;
					cg += (235 - cg) * ha / 256;
					cb += (215 - cb) * ha / 256;
				}
				int e = r16 - d16;
				int sa = shadow_lut[e < 0 ? 0 : (e >= SHADOW_N ? SHADOW_N - 1 : e)];
				cr = cr * (255 - sa) / 255;
				cg = cg * (255 - sa) / 255;
				cb = cb * (255 - sa) / 255;
				// over the ring's black: the colour premultiplied by its share
				cr = cr * cov / a;
				cg = cg * cov / a;
				cb = cb * cov / a;
			}
			col[i] = pack565(cr * fr / 255, cg * fg / 255, cb * fb / 255);
			alpha[i] = (uint8_t)(a * 255 / 256);
		}
	}
	r_drawn[k] = r;
	pic_changed(p, img_disc[k]);
}

static void reels_update(bool force) {
	float p = shown_progress();
	float r[2] = {R_MIN + (R_MAX - R_MIN) * (1 - p), R_MIN + (R_MAX - R_MIN) * p};
	for (int k = 0; k < 2; k++) {
		if (force || fabsf(r[k] - r_drawn[k]) >= DISC_STEP) {
			draw_disc(k, r[k]);
		}
	}
}

// ---------------------------------------------------------------------------
// The label
// ---------------------------------------------------------------------------

static inline void cover_px(const cover_image_t *cv, float fx, float fy, int *r, int *g, int *b) {
	int w = (int)cv->dsc.header.w, h = (int)cv->dsc.header.h;
	int stride = (int)cv->dsc.header.stride / 2;
	const uint16_t *px = (const uint16_t *)cv->dsc.data;
	fx = clampf(fx - 0.5f, 0, (float)(w - 1));
	fy = clampf(fy - 0.5f, 0, (float)(h - 1));
	int x0 = (int)fx, y0 = (int)fy;
	int x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < h ? y0 + 1 : y0;
	int ax = (int)((fx - x0) * 256), ay = (int)((fy - y0) * 256);
	int r00, g00, b00, r10, g10, b10, r01, g01, b01, r11, g11, b11;
	unpack565(px[y0 * stride + x0], &r00, &g00, &b00);
	unpack565(px[y0 * stride + x1], &r10, &g10, &b10);
	unpack565(px[y1 * stride + x0], &r01, &g01, &b01);
	unpack565(px[y1 * stride + x1], &r11, &g11, &b11);
	int rt = r00 * (256 - ax) + r10 * ax, rb = r01 * (256 - ax) + r11 * ax;
	int gt = g00 * (256 - ax) + g10 * ax, gb = g01 * (256 - ax) + g11 * ax;
	int bt = b00 * (256 - ax) + b10 * ax, bb = b01 * (256 - ax) + b11 * ax;
	*r = (rt * (256 - ay) + rb * ay) >> 16;
	*g = (gt * (256 - ay) + gb * ay) >> 16;
	*b = (bt * (256 - ay) + bb * ay) >> 16;
}

// The paper: the cover, cropped to fill (background-size: cover), with the
// design's faint sheen across it.
static void paint_paper(void) {
	const cover_image_t *cv = cover_now;
	bool have = cv && cv->dsc.data && cv->dsc.header.cf == LV_COLOR_FORMAT_RGB565 && cv->dsc.header.w > 0;
	float cw = have ? (float)cv->dsc.header.w : 1, ch = have ? (float)cv->dsc.header.h : 1;
	float sc = fmaxf(605.0f / cw, 260.0f / ch);
	float ox = (605.0f - cw * sc) / 2, oy = (260.0f - ch * sc) / 2;
	// linear-gradient(160deg, white 10% at 0, clear at 40%, black 10% at 100%)
	const float gdx = 0.34202f, gdy = 0.93969f;
	const float glen = 605.0f * gdx + 260.0f * gdy;
	for (int j = 0; j < LABEL_H; j++) {
		float v = (j + 0.5f) / F;
		uint8_t *row = lab + (size_t)j * LABEL_W * 3;
		for (int i = 0; i < LABEL_W; i++) {
			float u = (i + 0.5f) / F;
			int r, g, b;
			if (have) {
				cover_px(cv, (u - ox) / sc, (v - oy) / sc, &r, &g, &b);
			} else {
				r = 0x2b, g = 0x2b, b = 0x31;
			}
			float t = ((u - 302.5f) * gdx + (v - 130.0f) * gdy) / glen + 0.5f;
			if (t < 0.4f) {
				float a = 0.10f * (1 - t / 0.4f);
				r += (int)((255 - r) * a);
				g += (int)((255 - g) * a);
				b += (int)((255 - b) * a);
			} else {
				float a = 0.10f * (t - 0.4f) / 0.6f;
				r -= (int)(r * a);
				g -= (int)(g * a);
				b -= (int)(b * a);
			}
			row[i * 3] = (uint8_t)clampi(r, 0, 255);
			row[i * 3 + 1] = (uint8_t)clampi(g, 0, 255);
			row[i * 3 + 2] = (uint8_t)clampi(b, 0, 255);
		}
	}
}

// Photographs `obj` off the stage and lays it on the paper at (x, y).
static void stamp(lv_obj_t *obj, int x, int y) {
	lv_obj_update_layout(stage);
	lv_draw_buf_t *shot = lv_snapshot_take(obj, LV_COLOR_FORMAT_ARGB8888);
	if (!shot) {
		fprintf(stderr, "tape: snapshot failed\n");
		return;
	}
	int w = (int)shot->header.w, h = (int)shot->header.h, stride = (int)shot->header.stride;
	for (int sy = 0; sy < h; sy++) {
		int ly = y + sy;
		if (ly < 0 || ly >= LABEL_H) {
			continue;
		}
		const uint8_t *s = shot->data + (size_t)sy * stride;
		uint8_t *d = lab + (size_t)ly * LABEL_W * 3;
		for (int sx = 0; sx < w; sx++) {
			int lx = x + sx;
			if (lx < 0 || lx >= LABEL_W) {
				continue;
			}
			const uint8_t *p = s + sx * 4; // B G R A
			int a = p[3];
			uint8_t *q = d + lx * 3;
			q[0] = (uint8_t)((p[2] * a + q[0] * (255 - a)) / 255);
			q[1] = (uint8_t)((p[1] * a + q[1] * (255 - a)) / 255);
			q[2] = (uint8_t)((p[0] * a + q[2] * (255 - a)) / 255);
		}
	}
	lv_draw_buf_destroy(shot);
}

// box-shadow: 0 1px 0 rgba(0,0,0,.15) under the title strip.
static void title_strip_shadow(void) {
	int y = title_strip_y + title_strip_h;
	if (y >= LABEL_H) {
		return;
	}
	uint8_t *d = lab + (size_t)y * LABEL_W * 3;
	for (int x = title_strip_x; x < title_strip_x + title_strip_w && x < LABEL_W; x++) {
		for (int c = 0; c < 3; c++) {
			d[x * 3 + c] = (uint8_t)(d[x * 3 + c] * 85 / 100);
		}
	}
}

// Turns the paper onto the screen: masked to the label's shape, glossed, over
// its shadow.
static void compose_label(void) {
	const int ow = LABEL_H + 2 * SHADOW_M, oh = LABEL_W + 2 * SHADOW_M;
	uint16_t *col = (uint16_t *)pic_label.buf;
	uint8_t *alpha = pic_label.buf + (size_t)ow * oh * 2;
	for (int y = 0; y < oh; y++) {
		for (int x = 0; x < ow; x++) {
			size_t o = (size_t)y * ow + x;
			int sh = shadow_a[o];
			int ddx = x - SHADOW_M, ddy = y - SHADOW_M;
			int m = 0;
			int r = 0, g = 0, b = 0;
			if (ddx >= 0 && ddx < LABEL_H && ddy >= 0 && ddy < LABEL_W) {
				m = mask_a[(size_t)ddy * LABEL_H + ddx];
				if (m) {
					int u = LABEL_W - 1 - ddy, v = ddx;
					const uint8_t *p = lab + ((size_t)v * LABEL_W + u) * 3;
					int gx = LABEL_X + ddx - SHELL_X, gy = LABEL_Y + ddy - SHELL_Y;
					const uint8_t *gp = gloss_rgb + ((size_t)gy * SHELL_W + gx) * 3;
					r = screen_add(p[0], gp[0]);
					g = screen_add(p[1], gp[1]);
					b = screen_add(p[2], gp[2]);
				}
			}
			// the label over its (black) shadow
			int a = m + sh * (255 - m) / 255;
			if (a <= 0) {
				col[o] = 0;
				alpha[o] = 0;
				continue;
			}
			col[o] = pack565(r * m / a, g * m / a, b * m / a);
			alpha[o] = (uint8_t)a;
		}
	}
	pic_changed(&pic_label, img_label);
}

// The artist strip, on its own so the clock on it can change every second
// without the whole label being made again.
// Where a rectangle of the artist strip (strip pixels, the right way up) lands
// on the screen once turned.
static void strip_to_screen(int u1, int v1, int u2, int v2, lv_area_t *out) {
	const int along = strip_u1 - strip_u0;
	const int x0 = LABEL_X + strip_v0, y0 = LABEL_Y + (LABEL_W - strip_u1);
	out->x1 = x0 + v1;
	out->x2 = x0 + v2;
	out->y1 = y0 + (along - 1 - u2);
	out->y2 = y0 + (along - 1 - u1);
}

// Puts an RGB888 patch of the strip (strip pixels, the right way up, at
// (u, v)) onto the turned strip picture, through the gloss.
static void strip_paste(const uint8_t *rgb, int pw, int ph, int u, int v) {
	const int across = strip_v1 - strip_v0, along = strip_u1 - strip_u0;
	const int x0 = LABEL_X + strip_v0, y0 = LABEL_Y + (LABEL_W - strip_u1);
	uint16_t *d = (uint16_t *)pic_strip.buf;
	for (int j = 0; j < ph; j++) {
		int x = v + j; // across the strip on the screen
		if (x < 0 || x >= across) {
			continue;
		}
		for (int i = 0; i < pw; i++) {
			int y = along - 1 - (u + i);
			if (y < 0 || y >= along) {
				continue;
			}
			const uint8_t *s = rgb + ((size_t)j * pw + i) * 3;
			int gx = x0 + x - SHELL_X, gy = y0 + y - SHELL_Y;
			const uint8_t *gp = gloss_rgb + ((size_t)gy * SHELL_W + gx) * 3;
			d[(size_t)y * across + x] = pack565(screen_add(s[0], gp[0]), screen_add(s[1], gp[1]), screen_add(s[2], gp[2]));
		}
	}
}

// The clock: its characters from the glyphs drawn at the start, right-aligned
// in the room left for it, and only that bit of the screen drawn again.
static void time_patch(void) {
	if (!glyph_w || !pic_strip.buf) {
		return;
	}
	const int tw = glyph_w * TIME_CHARS;
	if (!time_buf) {
		time_buf = malloc((size_t)tw * glyph_h * 3);
		if (!time_buf) {
			return;
		}
	}
	uint8_t *buf = time_buf;
	for (int i = 0; i < tw * glyph_h; i++) {
		buf[i * 3] = 0xF4, buf[i * 3 + 1] = 0xEF, buf[i * 3 + 2] = 0xE3;
	}
	int n = (int)strlen(time_text);
	const char *t = time_text + (n > TIME_CHARS ? n - TIME_CHARS : 0); // an hour-long track keeps its tail
	n = (int)strlen(t);
	for (int k = 0; k < n; k++) {
		const char *at = strchr(GLYPHS, t[k]);
		if (!at || !t[k]) {
			continue;
		}
		const uint8_t *g = glyph_px[at - GLYPHS];
		if (!g) {
			continue;
		}
		int x = tw - (n - k) * glyph_w;
		for (int y = 0; y < glyph_h; y++) {
			memcpy(buf + ((size_t)y * tw + x) * 3, g + (size_t)y * glyph_w * 3, (size_t)glyph_w * 3);
		}
	}
	lv_area_t ta;
	lv_obj_get_coords(lbl_time, &ta);
	lv_area_t sa;
	lv_obj_get_coords(artist_strip, &sa);
	int u = ta.x2 + 1 - sa.x1 - tw, v = ta.y1 - sa.y1 + (lv_area_get_height(&ta) - glyph_h) / 2;
	strip_paste(buf, tw, glyph_h, u, v);
	lv_area_t scr;
	strip_to_screen(u, v, u + tw - 1, v + glyph_h - 1, &scr);
	lv_image_cache_drop(&pic_strip.dsc);
	if (img_strip) {
		lv_obj_invalidate_area(img_strip, &scr);
	}
}

// The artist strip: its four icons, the artist and the room for the clock,
// photographed once per track (and when an icon changes), turned, glossed.
static void compose_strip(void) {
	lv_label_set_text(lbl_time, "");
	lv_obj_update_layout(stage);
	lv_draw_buf_t *shot = lv_snapshot_take(artist_strip, LV_COLOR_FORMAT_ARGB8888);
	if (!shot) {
		return;
	}
	int sw = (int)shot->header.w, shh = (int)shot->header.h, stride = (int)shot->header.stride;
	int w = strip_v1 - strip_v0, h = strip_u1 - strip_u0; // on screen: across, along
	uint16_t *d = (uint16_t *)pic_strip.buf;
	int x0 = LABEL_X + strip_v0, y0 = LABEL_Y + (LABEL_W - strip_u1);
	for (int y = 0; y < h; y++) {
		int su = h - 1 - y; // column in the shot
		for (int x = 0; x < w; x++) {
			int sv = x; // row in the shot
			int r = 0xf4, g = 0xef, b = 0xe3;
			if (su >= 0 && su < sw && sv >= 0 && sv < shh) {
				const uint8_t *p = shot->data + (size_t)sv * stride + su * 4;
				r = p[2];
				g = p[1];
				b = p[0];
			}
			int gx = x0 + x - SHELL_X, gy = y0 + y - SHELL_Y;
			const uint8_t *gp = gloss_rgb + ((size_t)gy * SHELL_W + gx) * 3;
			d[(size_t)y * w + x] = pack565(screen_add(r, gp[0]), screen_add(g, gp[1]), screen_add(b, gp[2]));
		}
	}
	lv_draw_buf_destroy(shot);
	pic_changed(&pic_strip, img_strip);
	hit_place(lyr_l, key_btn[K_LYRICS]);
	hit_place(menu_l, key_btn[K_MENU]);
	hit_place(shuf_l, key_btn[K_SHUF_L]);
	hit_place(rep_l, key_btn[K_REP_L]);
	time_patch();
}

// The title strip again, onto the label picture as it stands: for play/pause,
// and the time and the battery beside the album.
static void title_patch(void) {
	if (!pic_label.buf || !title_strip) {
		return;
	}
	lv_obj_update_layout(stage);
	lv_draw_buf_t *shot = lv_snapshot_take(title_strip, LV_COLOR_FORMAT_ARGB8888);
	if (!shot) {
		return;
	}
	const int ow = LABEL_H + 2 * SHADOW_M;
	uint16_t *col = (uint16_t *)pic_label.buf;
	int sw = (int)shot->header.w, sh = (int)shot->header.h, stride = (int)shot->header.stride;
	for (int sv = 0; sv < sh; sv++) {
		int v = title_strip_y + sv;
		for (int su = 0; su < sw; su++) {
			int u = title_strip_x + su;
			if (u < 0 || u >= LABEL_W || v < 0 || v >= LABEL_H) {
				continue;
			}
			int ddx = v, ddy = LABEL_W - 1 - u;
			if (!mask_a[(size_t)ddy * LABEL_H + ddx]) {
				continue;
			}
			const uint8_t *q = shot->data + (size_t)sv * stride + su * 4;
			int gx = LABEL_X + ddx - SHELL_X, gy = LABEL_Y + ddy - SHELL_Y;
			const uint8_t *gp = gloss_rgb + ((size_t)gy * SHELL_W + gx) * 3;
			size_t o = (size_t)(ddy + SHADOW_M) * ow + (ddx + SHADOW_M);
			col[o] = pack565(screen_add(q[2], gp[0]), screen_add(q[1], gp[1]), screen_add(q[0], gp[2]));
		}
	}
	lv_draw_buf_destroy(shot);
	lv_area_t scr;
	label_to_screen(title_strip, &scr);
	lv_image_cache_drop(&pic_label.dsc);
	if (img_label) {
		lv_obj_invalidate_area(img_label, &scr);
	}
}

static void rebuild_label(void) {
	label_keys_paint();
	paint_paper();
	stamp(title_strip, title_strip_x, title_strip_y);
	title_strip_shadow();
	compose_label();
	hit_place(title_strip, key_btn[K_PLAY_L]); // the whole strip plays and pauses
	compose_strip();
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// The hubs
//
// One picture of the hub, tinted once per cover. Both reels show it, and the
// display turns each to the angle of the moment as it draws it: any angle at
// all, on every refresh, so the turning is as smooth as the panel allows.
// ---------------------------------------------------------------------------

// The hubs keep their own grey: the tint stops at the shell and the tape
// (the v7C board), so they read as metal against the coloured plastic.
static void tint_hub(void) {
	const int fr = 255, fg = 255, fb = 255;
	uint8_t *d = pic_hub.buf;
	const uint8_t *s = hub_rgba;
	for (int i = 0; i < HUB * HUB; i++, s += 4, d += 4) {
		d[0] = (uint8_t)(s[2] * fb / 255); // B G R A
		d[1] = (uint8_t)(s[1] * fg / 255);
		d[2] = (uint8_t)(s[0] * fr / 255);
		d[3] = s[3];
	}
	pic_changed(&pic_hub, img_hub[0]);
	if (img_hub[1]) {
		lv_obj_invalidate(img_hub[1]);
	}
}

static bool spin_wanted(void) {
	return ready && shown && playing && !lyr_open && !menu_open && player_sheet_is_open() && power_screen_is_on();
}

static int32_t angle_now(void) {
	if (!spinning) {
		return spin_angle;
	}
	uint64_t turned = (uint64_t)lv_tick_elaps(spin_since) * 3600 / SPIN_MS;
	return (int32_t)((spin_angle + (int32_t)(turned % 3600)) % 3600);
}

static void put_angle(int32_t a) {
	lv_image_set_rotation(img_hub[0], a);
	// the take-up reel a little behind, so the two are not in lockstep
	lv_image_set_rotation(img_hub[1], (a + 720) % 3600);
}

static void spin_sync(void) {
	if (!spin_timer) {
		return;
	}
	bool want = spin_wanted();
	if (want && !spinning) {
		spinning = true;
		spin_since = lv_tick_get();
		lv_timer_resume(spin_timer);
	} else if (!want && spinning) {
		spin_angle = angle_now();
		spinning = false;
		lv_timer_pause(spin_timer);
	}
}

// Once per display refresh: the angle the reels have reached by now.
static void spin_cb(lv_timer_t *t) {
	(void)t;
	if (!spin_wanted()) {
		spin_sync();
		return;
	}
	static int32_t last = -1;
	int32_t a = angle_now();
	if (a != last) {
		last = a;
		put_angle(a);
	}
}

// ---------------------------------------------------------------------------
// Colours from the cover
// ---------------------------------------------------------------------------

static int luma_of(uint32_t c) { return (int)((((c >> 16) & 0xFF) * 299 + ((c >> 8) & 0xFF) * 587 + (c & 0xFF) * 114) / 1000); }

static uint32_t scaled(uint32_t c, int num, int den) {
	int r = (int)((c >> 16) & 0xFF) * num / den, g = (int)((c >> 8) & 0xFF) * num / den, b = (int)(c & 0xFF) * num / den;
	return ((uint32_t)clampi(r, 0, 255) << 16) | ((uint32_t)clampi(g, 0, 255) << 8) | (uint32_t)clampi(b, 0, 255);
}

// The "A" on the cream strip: the cover's colour, darkened as far as it takes
// to stay legible there (a pale yellow would vanish on cream).
static uint32_t a_color(void) {
	if (!tone) {
		return ORANGE;
	}
	int l = luma_of(tone);
	return l > 140 ? scaled(tone, 140, l) : tone;
}

// A lit key on black: the cover's colour, lifted toward white if it is too
// dark to see there.
static uint32_t key_color(void) {
	if (!tone) {
		return ORANGE;
	}
	int l = luma_of(tone);
	if (l >= 110) {
		return tone;
	}
	int r = (tone >> 16) & 0xFF, g = (tone >> 8) & 0xFF, b = tone & 0xFF;
	int step = (110 - l) * 255 / (255 - l);
	r += (255 - r) * step / 255;
	g += (255 - g) * step / 255;
	b += (255 - b) * step / 255;
	return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

// ---------------------------------------------------------------------------
// The scrub lines
// ---------------------------------------------------------------------------


static float shown_progress(void) {
	if (scrubbing) {
		return scrub_p;
	}
	if (live) {
		return 0.5f;
	}
	if (total_now <= 0) {
		return 0;
	}
	return clampf((float)(pos_now / total_now), 0, 1);
}

// Each line a tenth of the track: white once that tenth has played, grey
// before. Counted from the lowest line (held sideways, the left one).
static void lines_update(void) {
	if (!scrub) {
		return;
	}
	float p = live ? 0 : shown_progress();
	int done = (int)floorf(p * LINES + 1e-4f);
	static int last = -1;
	static lv_obj_t *last_first;
	if (done == last && last_first == line_obj[0]) {
		return;
	}
	last = done;
	last_first = line_obj[0];
	for (int i = 0; i < LINES; i++) {
		bool played = (LINES - 1 - i) < done;
		lv_obj_set_style_bg_color(line_obj[i], lv_color_hex(played ? LINE_PLAYED : LINE_TO_COME), 0);
	}
}

static void set_time_text(double position) {
	char t[32];
	if (live) {
		snprintf(t, sizeof(t), "LIVE");
	} else {
		char a[16], b[16];
		fmt_time(a, sizeof(a), position);
		fmt_time(b, sizeof(b), total_now);
		snprintf(t, sizeof(t), "%s / %s", a, b);
	}
	if (strcmp(t, time_text) != 0) {
		snprintf(time_text, sizeof(time_text), "%s", t);
		if (shown) {
			time_patch();
		}
	}
}

static void scrub_to_finger(void) {
	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);
	// Along the stack of lines: the lowest (held sideways, the left) is the
	// start, the highest the end.
	const float span = (LINES - 1) * LINE_DGAP + LINE_DTHICK;
	const float top = dy(LINE_DCY - span / 2);
	scrub_p = clampf(1.0f - ((float)p.y - top) / (span * S), 0, 1);
	lines_update();
	reels_update(false);
	set_time_text(scrub_p * total_now);
}

static void scrub_cb(lv_event_t *e) {
	lv_event_code_t code = lv_event_get_code(e);
	if (live || total_now <= 0) {
		return;
	}
	if (code == LV_EVENT_PRESSED) {
		scrubbing = true;
		scrub_to_finger();
	} else if (code == LV_EVENT_PRESSING) {
		if (scrubbing) {
			scrub_to_finger();
		}
	} else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		if (!scrubbing) {
			return;
		}
		scrub_to_finger();
		scrubbing = false;
		pos_now = scrub_p * total_now;
		if (act.seek) {
			act.seek(pos_now);
		}
	}
}

// ---------------------------------------------------------------------------
// The keys
// ---------------------------------------------------------------------------

static bool shuffle_on(void) {
	playback_mode_t m = playlist_get_mode();
	return m == PLAYBACK_MODE_SHUFFLE || m == PLAYBACK_MODE_SHUFFLE_REPEAT;
}

// 0 off, 1 the queue, 2 the track
static int repeat_state(void) {
	switch (playlist_get_mode()) {
	case PLAYBACK_MODE_REPEAT_ALL:
	case PLAYBACK_MODE_SHUFFLE_REPEAT:
		return 1;
	case PLAYBACK_MODE_REPEAT_ONE:
		return 2;
	default:
		return 0;
	}
}

static void set_modes(bool shuffle, int repeat) {
	playback_mode_t m;
	if (shuffle) {
		m = repeat ? PLAYBACK_MODE_SHUFFLE_REPEAT : PLAYBACK_MODE_SHUFFLE;
	} else {
		m = repeat == 2 ? PLAYBACK_MODE_REPEAT_ONE : (repeat == 1 ? PLAYBACK_MODE_REPEAT_ALL : PLAYBACK_MODE_NORMAL);
	}
	if (m != playlist_get_mode()) {
		playlist_set_mode(m);
	}
	if (act.modes_changed) {
		act.modes_changed();
	}
	tape_modes_refresh();
}

static void key_paint(int k, int icon, uint32_t color, lv_opa_t opa) {
	if (!key_icon[k]) {
		return; // no key row
	}
	lv_image_set_src(key_icon[k], &icons[icon].dsc);
	lv_obj_set_style_image_recolor(key_icon[k], lv_color_hex(color), 0);
	lv_obj_set_style_image_recolor_opa(key_icon[k], LV_OPA_COVER, 0);
	lv_obj_set_style_image_opa(key_icon[k], opa, 0);
}

static void keys_paint(void) {
	uint32_t lit = key_color();
	bool shuf = shuffle_on();
	int rep = repeat_state();
	key_paint(K_SHUFFLE, IC_SHUFFLE, shuf ? lit : KEY_DIM, shuf ? LV_OPA_COVER : 140);
	key_paint(K_PREV, IC_PREV, KEY_DIM, 191);
	key_paint(K_PLAY, playing ? IC_PAUSE : IC_PLAY, 0xF5F5F7, 242);
	key_paint(K_NEXT, IC_NEXT, KEY_DIM, 191);
	key_paint(K_REPEAT, rep == 2 ? IC_REPEAT1 : IC_REPEAT, rep ? lit : KEY_DIM, rep ? LV_OPA_COVER : 140);
	label_keys_paint();
	if (lyr_dot) {
		lv_obj_set_style_bg_color(lyr_dot, lv_color_hex(lit), 0);
		lv_obj_set_style_bg_color(lyr_bar_fill, lv_color_hex(lit), 0);
	}
}

// ---------------------------------------------------------------------------
// The keys printed on the label
// ---------------------------------------------------------------------------

static void title_patch(void);

// The label's own coordinates (stage pixels, the right way up) of an object on
// the stage, put where they land on the screen once the label is turned.
static void label_to_screen(lv_obj_t *obj, lv_area_t *out) {
	// The strips are laid out at the stage's corner and photographed onto the
	// label at their own places: find which, and add its place.
	lv_obj_t *strip = obj;
	while (strip && strip != title_strip && strip != artist_strip) {
		strip = lv_obj_get_parent(strip);
	}
	lv_area_t a, sa;
	lv_obj_get_coords(obj, &a);
	int ou = 0, ov = 0;
	if (strip) {
		lv_obj_get_coords(strip, &sa);
		ou = (strip == title_strip ? title_strip_x : strip_u0) - sa.x1;
		ov = (strip == title_strip ? title_strip_y : strip_v0) - sa.y1;
	}
	lv_area_move(&a, ou, ov);
	out->x1 = LABEL_X + a.y1;
	out->x2 = LABEL_X + a.y2;
	out->y1 = LABEL_Y + (LABEL_W - 1 - a.x2);
	out->y2 = LABEL_Y + (LABEL_W - 1 - a.x1);
}

// A touch area over a printed key, at least TICK_HIT each way.
static void hit_place(lv_obj_t *printed, lv_obj_t *hit) {
	if (!hit || !printed) {
		return;
	}
	lv_area_t scr;
	label_to_screen(printed, &scr);
	int w = lv_area_get_width(&scr), h = lv_area_get_height(&scr);
	int hw = w < TICK_HIT ? TICK_HIT : w, hh = h < TICK_HIT ? TICK_HIT : h;
	lv_obj_set_pos(hit, (scr.x1 + scr.x2) / 2 - hw / 2, (scr.y1 + scr.y2) / 2 - hh / 2);
	lv_obj_set_size(hit, hw, hh);
}

// Play/pause in the cover's colour square; shuffle, lyrics and repeat in the
// cover's colour, full when on and faded when off; the menu's dots always
// full: what the label shows, made again only where it changed.
static bool lk_playing = false;
static int lk_shuf = -1, lk_rep = -1, lk_lyr = -1;
static uint32_t lk_color;

static void label_keys_paint(void) {
	if (!play_sq) {
		return;
	}
	uint32_t c = a_color();
	bool shuf = shuffle_on();
	int rep = repeat_state();
	bool title_dirty = lk_playing != playing || lk_color != c;
	bool strip_dirty = lk_shuf != (int)shuf || lk_rep != rep || lk_lyr != (int)lyr_open || lk_color != c;
	lk_playing = playing;
	lk_shuf = shuf;
	lk_rep = rep;
	lk_lyr = lyr_open;
	lk_color = c;
	lv_obj_set_style_bg_color(play_sq, lv_color_hex(c), 0);
	lv_image_set_src(play_ic, &icons[playing ? IL_PAUSE : IL_PLAY].dsc);
	lv_obj_set_style_image_recolor(shuf_ic, lv_color_hex(c), 0);
	lv_obj_set_style_image_opa(shuf_ic, shuf ? LV_OPA_COVER : 97, 0);
	lv_image_set_src(rep_ic, &icons[rep == 2 ? IL_REPEAT1 : IL_REPEAT].dsc);
	lv_obj_set_style_image_recolor(rep_ic, lv_color_hex(c), 0);
	lv_obj_set_style_image_opa(rep_ic, rep ? LV_OPA_COVER : 97, 0);
	lv_obj_set_style_image_recolor(lyr_ic, lv_color_hex(c), 0);
	lv_obj_set_style_image_opa(lyr_ic, lyr_open ? LV_OPA_COVER : 97, 0);
	lv_obj_set_style_image_recolor(menu_ic, lv_color_hex(c), 0);
	if (shown && title_dirty) {
		title_patch();
	}
	if (shown && strip_dirty) {
		compose_strip();
	}
}

static void ahead_ask(void);

void tape_modes_refresh(void) {
	if (ready) {
		keys_paint();
		ahead_ask(); // shuffle changes what comes next
	}
}

static void key_cb(lv_event_t *e) {
	if (player_sheet_drag_active()) {
		return; // the press began a swipe of the sheet
	}
	int k = (int)(intptr_t)lv_event_get_user_data(e);
	// What is printed on the label, and the reels, do what the row's keys do.
	switch (k) {
	case K_PLAY_L:
		k = K_PLAY;
		break;
	case K_SHUF_L:
		k = K_SHUFFLE;
		break;
	case K_REP_L:
		k = K_REPEAT;
		break;
	case K_NEXT_R:
		k = K_NEXT;
		break;
	case K_PREV_R:
		k = K_PREV;
		break;
	}
	switch (k) {
	case K_SHUFFLE:
		set_modes(!shuffle_on(), repeat_state());
		break;
	case K_REPEAT: {
		int rep = repeat_state();
		// With shuffle on, "this track again" means nothing: off and on.
		rep = shuffle_on() ? (rep ? 0 : 1) : (rep + 1) % 3;
		set_modes(shuffle_on(), rep);
		break;
	}
	case K_LYRICS:
		if (lyr_open) {
			tape_lyrics_show(false);
		} else if (act.lyrics) {
			act.lyrics();
		}
		break;
	case K_MENU:
		if (menu_open) {
			tape_menu_close();
		} else if (act.menu) {
			// The player opens its menu as it would anywhere; the popover hands
			// it to tape_menu_take(), which shows it over the tape instead.
			act.menu(key_btn[K_MENU]);
		}
		break;
	case K_PREV:
		if (act.prev) {
			act.prev();
		}
		break;
	case K_PLAY:
		if (act.play_pause) {
			act.play_pause();
		}
		break;
	case K_NEXT:
		if (act.next) {
			act.next();
		}
		break;
	}
}

// ---------------------------------------------------------------------------
// The time and the battery, on the title strip
// ---------------------------------------------------------------------------

// What the status line used to say, printed beside the album in its type. The
// title strip is printed again only when either has changed: once a minute at
// most, and the battery's few steps a day.
static void status_refresh(void) {
	if (!ready || !lbl_clock) {
		return;
	}
	char t[16] = "--:--";
	if (clock_is_set()) {
		time_t now = time(NULL);
		struct tm local;
		localtime_r(&now, &local);
		char suffix[8] = "";
		clock_format_hm_parts(t, sizeof(t), suffix, sizeof(suffix), local.tm_hour, local.tm_min);
		if (suffix[0]) {
			strncat(t, suffix, sizeof(t) - strlen(t) - 1);
		}
	}
	device_state_t state;
	device_state_get(&state);
	char b[8] = "";
	if (state.battery_percent[0] >= '0' && state.battery_percent[0] <= '9') {
		snprintf(b, sizeof(b), "%d%%", clampi(atoi(state.battery_percent), 0, 100));
	}
	if (!strcmp(t, clock_text) && !strcmp(b, batt_text)) {
		return;
	}
	snprintf(clock_text, sizeof(clock_text), "%s", t);
	snprintf(batt_text, sizeof(batt_text), "%s", b);
	lv_label_set_text(lbl_clock, t);
	lv_label_set_text(lbl_batt, b);
	lv_obj_set_hidden(lbl_batt, b[0] == 0);
	if (shown) {
		title_patch();
	}
}

static void status_cb(lv_timer_t *t) {
	(void)t;
	if (shown && player_sheet_is_open()) {
		status_refresh();
	}
}

// ---------------------------------------------------------------------------
// The lyrics over the tape
// ---------------------------------------------------------------------------

#define LYR_HOLD_MS 4000 // a finger moved the column: it is left alone this long
#define LYR_STEP_MS 350

static void lyr_scroll_exec(void *obj, int32_t y) { lv_obj_scroll_to_y(obj, y, LV_ANIM_OFF); }

static void lyr_centre(lv_obj_t *label) {
	lv_obj_update_layout(lyr_view);
	lv_area_t la, va;
	lv_obj_get_coords(label, &la);
	lv_obj_get_coords(lyr_view, &va);
	int32_t from = lv_obj_get_scroll_y(lyr_view);
	int32_t to = from + (la.y1 + la.y2) / 2 - (va.y1 + va.y2) / 2;
	if (to < 0) {
		to = 0;
	}
	lv_anim_delete(lyr_view, lyr_scroll_exec);
	if (to == from) {
		return;
	}
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, lyr_view);
	lv_anim_set_exec_cb(&a, lyr_scroll_exec);
	lv_anim_set_values(&a, from, to);
	lv_anim_set_duration(&a, LYR_STEP_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_start(&a);
}

static void lyr_scroll_cb(lv_event_t *e) {
	(void)e;
	if (lv_indev_active()) { // a finger, not the column following the music
		lv_anim_delete(lyr_view, lyr_scroll_exec);
		lyr_user_until = lv_tick_get() + LYR_HOLD_MS;
	}
}

static void lyr_line_cb(lv_event_t *e) {
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	if (!lyr_synced || i < 0 || i >= lyr_count || lyr_ms[i] < 0 || !act.seek) {
		return;
	}
	lyr_user_until = 0;
	act.seek(lyr_ms[i] / 1000.0);
}

static void lyr_paint_line(int i) {
	if (i < 0 || i >= lyr_count) {
		return;
	}
	lv_obj_t *l = lv_obj_get_child(lyr_view, i);
	if (!l) {
		return;
	}
	bool now = lyr_synced && i == lyr_lit;
	lv_obj_set_style_text_font(l, now ? font_lyr_now : font_lyr, 0);
	lv_opa_t opa = !lyr_synced ? 230 : (now ? LV_OPA_COVER : (i < lyr_lit ? 82 : 148));
	lv_obj_set_style_text_opa(l, opa, 0);
}

static void lyrics_paint(void) {
	for (int i = 0; i < lyr_count; i++) {
		lyr_paint_line(i);
	}
}

static void lyr_set_note(const char *text) {
	lv_label_set_text(lyr_note, text ? text : "");
	lv_obj_set_hidden(lyr_note, text == NULL);
}

static void lyr_head_text(void);
static void head_text(char *head, size_t size);

void tape_lyrics_set(const lyrics_t *lyrics) {
	if (!ready) {
		return;
	}
	lv_anim_delete(lyr_view, lyr_scroll_exec);
	lv_obj_clean(lyr_view);
	free(lyr_ms);
	lyr_ms = NULL;
	lyr_count = 0;
	lyr_lit = -2;
	lyr_user_until = 0;
	lyr_synced = false;
	lv_obj_scroll_to_y(lyr_view, 0, LV_ANIM_OFF);
	lyr_head_text();
	if (!lyrics) {
		lyr_set_note("…");
		return;
	}
	if (lyrics->count <= 0) {
		lyr_set_note(tr("lyrics_none"));
		return;
	}
	lyr_set_note(NULL);
	lyr_ms = malloc(sizeof(int32_t) * (size_t)lyrics->count);
	if (!lyr_ms) {
		return;
	}
	lyr_synced = lyrics->synced;
	for (int i = 0; i < lyrics->count; i++) {
		lyr_ms[i] = lyrics->lines[i].ms;
		lv_obj_t *l = lv_label_create(lyr_view);
		lv_label_set_text(l, lyrics->lines[i].text[0] ? lyrics->lines[i].text : " ");
		lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
		lv_obj_set_width(l, lv_pct(100));
		lv_obj_set_style_text_color(l, lv_color_white(), 0);
		lv_obj_set_style_text_line_space(l, 2, 0);
		lv_obj_set_clickable(l, true);
		lv_obj_set_scrollable(l, false);
		lv_obj_add_event_cb(l, lyr_line_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
		lyr_count++;
	}
	lyrics_paint();
}

void tape_lyrics_follow(int line) {
	if (!ready || !lyr_open || !lyr_synced || lyr_count == 0) {
		return;
	}
	if (line >= lyr_count) {
		line = lyr_count - 1;
	}
	if (line != lyr_lit) {
		int was = lyr_lit;
		lyr_lit = line;
		int lo = was < line ? was : line, hi = was > line ? was : line;
		if (was == -2) { // first time: all of them
			lyrics_paint();
		} else {
			for (int i = lo < 0 ? 0 : lo; i <= hi; i++) {
				lyr_paint_line(i);
			}
		}
	}
	if (lyr_user_until && (int32_t)(lv_tick_get() - lyr_user_until) < 0) {
		return;
	}
	lyr_user_until = 0;
	lv_obj_t *target = lv_obj_get_child(lyr_view, line < 0 ? 0 : line);
	if (target) {
		lyr_centre(target);
	}
}

void tape_lyrics_show(bool on) {
	if (!ready || on == lyr_open || !lyr_panel) {
		return;
	}
	if (on) {
		tape_menu_close(); // one panel at a time
	}
	lyr_open = on;
	lv_obj_set_hidden(lyr_panel, !on);
	lyr_lit = -2;
	keys_paint(); // the lyrics icon, full or faded
	spin_sync();
}

bool tape_lyrics_shown(void) { return ready && lyr_open; }

// ---------------------------------------------------------------------------
// Looking ahead
//
// A skip used to change the label in two steps: the new title on the old
// cover at once, then -- once the player had asked whether the picture was
// another, decoded it with its blurred backdrop and collected it on its poll --
// the new cover and colour. So the tape keeps two covers of its own: the next
// track's, made in the background while this one plays (the loader's lowest
// priority, the same picture its prefetch puts in the cache), and the last
// track's, kept when it moves on. A track change that finds its cover here
// paints the label, the shell's tint and the reels with the title, in one go;
// the player's own copy, when it arrives, is then the same picture and costs
// nothing. Anything else -- a track picked from a list -- goes as before.
// ---------------------------------------------------------------------------

typedef struct {
	char path[512];
	bool valid; // known: `has` says whether there is a picture
	bool has;
	cover_image_t cover; // owned
	uint32_t tone;
} kept_t;

static kept_t kept_next, kept_last;
static char path_now[512];
static bool cover_from_kept; // the label's cover came from kept_*, for path_now
static int ahead_w, ahead_h; // the size the player asks its covers at
static char ahead_asked[512];
static lv_timer_t *ahead_timer;

static void kept_clear(kept_t *k) {
	cover_free(&k->cover);
	memset(k, 0, sizeof(*k));
}

// The sleeve's colour, worked out as the player works it out.
static uint32_t tone_of(const cover_image_t *cv) {
	uint32_t t = 0;
	int luma = 0;
	bool light = false;
	if (cv->has_tone) {
		t = cv->tone;
	} else if (!cover_page_tone(cv, COVER_PAGE_LIGHT_FROM, &t, &luma, &light)) {
		t = 0;
	}
	return t ? cover_tone_stretched(t) : 0;
}

static void ahead_ask(void) {
	if (!ready || live || ahead_w <= 0 || ahead_h <= 0 || !power_screen_is_on()) {
		return;
	}
	char next[512];
	if (!playlist_peek_auto(next, sizeof(next)) || !next[0] || !strcmp(next, path_now)) {
		return;
	}
	if ((kept_next.valid && !strcmp(next, kept_next.path)) || !strcmp(next, ahead_asked) ||
		(kept_last.valid && !strcmp(next, kept_last.path))) {
		return;
	}
	snprintf(ahead_asked, sizeof(ahead_asked), "%s", next);
	coverloader_request_ahead(next, ahead_w, ahead_h);
	if (ahead_timer) {
		lv_timer_resume(ahead_timer);
	}
}

static void ahead_cb(lv_timer_t *t) {
	cover_image_t cv;
	memset(&cv, 0, sizeof(cv));
	char path[512] = "";
	bool finished = false;
	bool found = coverloader_take_ahead(&cv, path, sizeof(path), &finished);
	if (!finished) {
		return;
	}
	lv_timer_pause(t);
	if (strcmp(path, ahead_asked) != 0) {
		cover_free(&cv);
		return;
	}
	ahead_asked[0] = 0;
	kept_clear(&kept_next);
	snprintf(kept_next.path, sizeof(kept_next.path), "%s", path);
	kept_next.valid = true;
	kept_next.has = found && cv.pixels;
	if (kept_next.has) {
		kept_next.cover = cv;
		kept_next.cover.dsc.data = kept_next.cover.pixels;
		kept_next.tone = tone_of(&kept_next.cover);
		printf("tape: next cover kept, %ux%u\n", (unsigned)kept_next.cover.dsc.header.w, (unsigned)kept_next.cover.dsc.header.h);
	} else {
		cover_free(&cv);
	}
}

// What is on the label now, as a kept entry: its buffer handed over (`move`)
// or copied.
static void kept_from_now(kept_t *k, bool move) {
	kept_clear(k);
	if (!path_now[0]) {
		return;
	}
	snprintf(k->path, sizeof(k->path), "%s", path_now);
	k->valid = true;
	k->tone = tone;
	k->has = cover_now != NULL && cover_copy.pixels;
	if (!k->has) {
		return;
	}
	if (move) {
		k->cover = cover_copy;
		memset(&cover_copy, 0, sizeof(cover_copy));
		cover_copy_size = 0;
		cover_now = NULL;
	} else {
		size_t size = (size_t)cover_copy.dsc.header.stride * cover_copy.dsc.header.h;
		k->cover = cover_copy;
		k->cover.pixels = malloc(size);
		if (!k->cover.pixels) {
			memset(k, 0, sizeof(*k));
			return;
		}
		memcpy(k->cover.pixels, cover_copy.pixels, size);
	}
	k->cover.dsc.data = k->cover.pixels;
}

static void set_tint_from_tone(void) {
	if (tone) {
		tint_r = (uint8_t)(tone >> 16);
		tint_g = (uint8_t)(tone >> 8);
		tint_b = (uint8_t)tone;
		tint_amt = TINT_STRENGTH;
	} else {
		tint_r = tint_g = tint_b = 255;
		tint_amt = 0;
	}
}

static bool label_cover_pending; // a kept cover went up: the label is made again with the title

void tape_track_file(const char *path) {
	if (!ready) {
		return;
	}
	if (!path || !path[0]) {
		path_now[0] = 0;
		cover_from_kept = false;
		return;
	}
	if (!strcmp(path, path_now)) {
		return;
	}
	kept_t *hit = NULL;
	if (kept_next.valid && !strcmp(kept_next.path, path)) {
		hit = &kept_next;
	} else if (kept_last.valid && !strcmp(kept_last.path, path)) {
		hit = &kept_last;
	}
	if (hit) {
		kept_t found = *hit; // its buffer moves to the label
		memset(hit, 0, sizeof(*hit));
		kept_t leaving;
		memset(&leaving, 0, sizeof(leaving));
		kept_from_now(&leaving, true);
		kept_clear(&kept_last);
		kept_last = leaving;
		free(cover_copy.pixels);
		memset(&cover_copy, 0, sizeof(cover_copy));
		cover_copy_size = 0;
		cover_now = NULL;
		if (found.has) {
			cover_copy = found.cover;
			cover_copy.dsc.data = cover_copy.pixels;
			cover_copy_size = (size_t)cover_copy.dsc.header.stride * cover_copy.dsc.header.h;
			cover_now = &cover_copy;
		}
		tone = found.has ? found.tone : 0;
		set_tint_from_tone();
		compose_base();
		tint_hub();
		reels_update(true);
		cover_from_kept = true;
		label_cover_pending = true; // tape_set_track(), next, makes the label once
		printf("tape: cover ready ahead (%s)\n", hit == &kept_next ? "next" : "last");
	} else {
		// Not known: the old cover stays up until the player's arrives, as before.
		kept_t leaving;
		memset(&leaving, 0, sizeof(leaving));
		kept_from_now(&leaving, false);
		kept_clear(&kept_last);
		kept_last = leaving;
		cover_from_kept = false;
	}
	snprintf(path_now, sizeof(path_now), "%s", path);
	ahead_ask();
}

// ---------------------------------------------------------------------------
// Building
// ---------------------------------------------------------------------------

static bool load_art(void) {
	int w, h;
	shell_rgb = load_png("shell", 3, &w, &h);
	if (!shell_rgb || w != SHELL_W || h != SHELL_H) {
		return false;
	}
	gloss_rgb = load_png("gloss", 3, &w, &h);
	if (!gloss_rgb || w != SHELL_W || h != SHELL_H) {
		return false;
	}
	mask_a = load_png("mask", 1, &w, &h);
	if (!mask_a || w != LABEL_H || h != LABEL_W) {
		return false;
	}
	shadow_a = load_png("shadow", 1, &w, &h);
	if (!shadow_a || w != LABEL_H + 2 * SHADOW_M || h != LABEL_W + 2 * SHADOW_M) {
		return false;
	}
	hub_rgba = load_png("hub", 4, &w, &h);
	if (!hub_rgba || w != HUB || h != HUB) {
		return false;
	}
	for (int i = 0; i < IC_COUNT; i++) {
		uint8_t *px = load_png(ICON_FILES[i], 1, &w, &h);
		if (!px || !pic_alloc(&icons[i], w, h, LV_COLOR_FORMAT_A8)) {
			stbi_image_free(px);
			return false;
		}
		memcpy(icons[i].buf, px, (size_t)w * h);
		stbi_image_free(px);
	}
	return true;
}

static bool load_fonts(void) {
	font_a = load_font("tape-title.ttf", (int)(26 * F + 0.5f), &font_ui_24);
	font_title = load_font("tape-title.ttf", (int)(24 * F + 0.5f), &font_ui_22);
	font_mono_s = load_font("tape-mono-med.ttf", 10, &font_ui_14);
	font_artist = load_font("tape-artist.ttf", (int)(16 * F + 0.5f), &font_ui_14);
	font_mono = load_font("tape-mono.ttf", (int)(11 * F + 0.5f), &font_ui_14);
	font_lyr_now = load_font("tape-title.ttf", 27, &font_ui_26);
	font_lyr = load_font("tape-artist.ttf", 21, &font_ui_20);
	font_lyr_head = load_font("tape-mono.ttf", 11, &font_ui_14);
	font_menu = load_font("tape-artist.ttf", 24, &font_ui_24);
	return font_a && font_title && font_mono_s && font_artist && font_mono && font_lyr_now && font_lyr &&
		   font_lyr_head && font_menu;
}

static lv_obj_t *plain(lv_obj_t *parent) {
	lv_obj_t *o = lv_obj_create(parent);
	lv_obj_remove_style_all(o);
	lv_obj_set_scrollable(o, false);
	lv_obj_set_clickable(o, false);
	return o;
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color) {
	lv_obj_t *l = lv_label_create(parent);
	lv_obj_set_style_text_font(l, font, 0);
	lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
	lv_label_set_text(l, "");
	return l;
}

static lv_obj_t *image_at(lv_obj_t *parent, pic_t *p, int x, int y) {
	lv_obj_t *img = lv_image_create(parent);
	lv_image_set_src(img, &p->dsc);
	lv_obj_set_pos(img, x, y);
	lv_obj_set_clickable(img, false);
	return img;
}

// An icon on the artist strip, in a cell the strip's height, 30 design px long.
static lv_obj_t *strip_icon(int icon, lv_obj_t **ic) {
	lv_obj_t *cell = plain(artist_strip);
	lv_obj_set_size(cell, (int)(30 * F + 0.5f), strip_v1 - strip_v0);
	*ic = lv_image_create(cell);
	lv_image_set_src(*ic, &icons[icon].dsc);
	lv_obj_set_style_image_recolor_opa(*ic, LV_OPA_COVER, 0);
	lv_obj_center(*ic);
	return cell;
}

static void build_stage(void) {
	stage = lv_obj_create(NULL);
	lv_obj_remove_style_all(stage);
	lv_obj_set_size(stage, LABEL_W, LABEL_H);

	title_strip_x = (int)(TITLE_STRIP_L * F + 0.5f);
	title_strip_y = (int)(TITLE_STRIP_T * F + 0.5f);
	title_strip_w = LABEL_W - 2 * title_strip_x;
	title_strip_h = (int)(TITLE_STRIP_H * F + 0.5f);

	title_strip = plain(stage);
	lv_obj_set_size(title_strip, title_strip_w, title_strip_h);
	lv_obj_set_style_bg_color(title_strip, lv_color_hex(CREAM), 0);
	lv_obj_set_style_bg_opa(title_strip, LV_OPA_COVER, 0);
	lv_obj_set_style_pad_hor(title_strip, (int)(STRIP_PAD * F + 0.5f), 0);
	lv_obj_set_style_pad_column(title_strip, (int)(10 * F + 0.5f), 0);
	lv_obj_set_flex_flow(title_strip, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(title_strip, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	// Play/pause where the side letter would be: white in the cover's colour.
	const int sq = (int)(36 * F + 0.5f);
	play_sq = plain(title_strip);
	lv_obj_set_size(play_sq, sq, sq);
	lv_obj_set_style_radius(play_sq, (int)(3 * F + 0.5f), 0);
	lv_obj_set_style_bg_opa(play_sq, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(play_sq, lv_color_hex(ORANGE), 0);
	lv_obj_set_style_margin_left(play_sq, -(int)(4 * F + 0.5f), 0);
	play_ic = lv_image_create(play_sq);
	lv_image_set_src(play_ic, &icons[IL_PLAY].dsc);
	lv_obj_set_style_image_recolor(play_ic, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(play_ic, LV_OPA_COVER, 0);
	lv_obj_center(play_ic);

	lbl_title = text(title_strip, font_title, INK);
	lv_obj_set_flex_grow(lbl_title, 1);
	lv_obj_set_height(lbl_title, lv_font_get_line_height(font_title));
	lv_label_set_long_mode(lbl_title, LV_LABEL_LONG_MODE_DOTS);

	lv_obj_t *side = plain(title_strip);
	lv_obj_set_size(side, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(side, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
	lv_obj_set_style_pad_row(side, 1, 0);
	lbl_album = text(side, font_mono_s, INK_DIM);
	lv_obj_set_style_max_width(lbl_album, (int)(170 * F), 0);
	lv_label_set_long_mode(lbl_album, LV_LABEL_LONG_MODE_DOTS);
	lv_obj_set_height(lbl_album, lv_font_get_line_height(font_mono_s));
	lbl_index = text(side, font_mono_s, INK_DIM);

	// A thin rule, then the battery over the time, in the album's type.
	lv_obj_t *rule = plain(title_strip);
	lv_obj_set_size(rule, 1, (int)(30 * F + 0.5f));
	lv_obj_set_style_bg_color(rule, lv_color_hex(INK_DIM), 0);
	lv_obj_set_style_bg_opa(rule, 140, 0);
	lv_obj_t *now = plain(title_strip);
	lv_obj_set_size(now, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(now, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(now, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
	lv_obj_set_style_pad_row(now, 1, 0);
	lbl_batt = text(now, font_mono_s, INK_DIM);
	lbl_clock = text(now, font_mono_s, INK_DIM);

	strip_u0 = (int)(ARTIST_STRIP_L * F + 0.5f);
	strip_u1 = LABEL_W - (int)(ARTIST_STRIP_R * F + 0.5f);
	strip_v0 = (int)(ARTIST_STRIP_T * F + 0.5f);
	strip_v1 = (int)((ARTIST_STRIP_T + ARTIST_STRIP_H) * F + 0.5f);

	artist_strip = plain(stage);
	lv_obj_set_size(artist_strip, strip_u1 - strip_u0, strip_v1 - strip_v0);
	lv_obj_set_style_bg_color(artist_strip, lv_color_hex(CREAM), 0);
	lv_obj_set_style_bg_opa(artist_strip, LV_OPA_COVER, 0);
	lv_obj_set_style_pad_hor(artist_strip, (int)(6 * F + 0.5f), 0);
	lv_obj_set_style_pad_column(artist_strip, (int)(4 * F + 0.5f), 0);
	lv_obj_set_flex_flow(artist_strip, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(artist_strip, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	// Held sideways: shuffle, lyrics, the artist, the clock, the menu, repeat.
	shuf_l = strip_icon(IL_SHUFFLE, &shuf_ic);
	lyr_l = strip_icon(IL_LYRICS, &lyr_ic);

	lbl_artist = text(artist_strip, font_artist, INK);
	// Padding, not a margin: LVGL's flex grow leaves a margin out of its sums,
	// and the row would run past the strip's end by that much.
	lv_obj_set_style_pad_left(lbl_artist, (int)(14 * F + 0.5f), 0);
	lv_obj_set_flex_grow(lbl_artist, 1);
	lv_obj_set_height(lbl_artist, lv_font_get_line_height(font_artist));
	lv_label_set_long_mode(lbl_artist, LV_LABEL_LONG_MODE_DOTS);

	// The clock's room, kept whatever the time says so nothing moves.
	glyph_w = lv_font_get_glyph_width(font_mono, '0', 0);
	glyph_h = lv_font_get_line_height(font_mono);
	lbl_time = text(artist_strip, font_mono, INK_DIM);
	lv_obj_set_size(lbl_time, glyph_w * TIME_CHARS, glyph_h);

	lv_obj_t *gap = plain(artist_strip);
	lv_obj_set_size(gap, (int)(18 * F + 0.5f), 1);
	menu_l = strip_icon(IL_MORE, &menu_ic);
	rep_l = strip_icon(IL_REPEAT, &rep_ic);
	// Repeat's drawing sits further inside its square than shuffle's (4..18 of
	// 22 against 2..20): moved out by the difference, so the two ends of the
	// strip look the same.
	lv_obj_align(rep_ic, LV_ALIGN_CENTER, (int)lroundf(2.0f * 17.0f / 22.0f * F), 0);

	// Each character the clock can show, drawn once on the strip's cream.
	lv_obj_t *cell = plain(stage);
	lv_obj_set_size(cell, glyph_w, glyph_h);
	lv_obj_set_style_bg_color(cell, lv_color_hex(CREAM), 0);
	lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
	lv_obj_t *ch = text(cell, font_mono, INK_DIM);
	lv_obj_set_pos(ch, 0, 0);
	for (int i = 0; GLYPHS[i]; i++) {
		char one[2] = {GLYPHS[i], 0};
		lv_label_set_text(ch, one);
		lv_obj_update_layout(stage);
		lv_draw_buf_t *shot = lv_snapshot_take(cell, LV_COLOR_FORMAT_ARGB8888);
		if (!shot) {
			continue;
		}
		glyph_px[i] = malloc((size_t)glyph_w * glyph_h * 3);
		if (glyph_px[i]) {
			for (int y = 0; y < glyph_h && y < (int)shot->header.h; y++) {
				for (int x = 0; x < glyph_w && x < (int)shot->header.w; x++) {
					const uint8_t *p = shot->data + (size_t)y * shot->header.stride + x * 4;
					uint8_t *q = glyph_px[i] + ((size_t)y * glyph_w + x) * 3;
					q[0] = p[2], q[1] = p[1], q[2] = p[0];
				}
			}
		}
		lv_draw_buf_destroy(shot);
	}
	lv_obj_delete(cell);
}

static void build_window_gloss(void) {
	uint16_t *d = (uint16_t *)pic_window.buf;
	for (int y = 0; y < LABEL_W; y++) {
		for (int x = 0; x < LABEL_H; x++) {
			int m = mask_a[(size_t)y * LABEL_H + x];
			int gx = LABEL_X + x - SHELL_X, gy = LABEL_Y + y - SHELL_Y;
			const uint8_t *gp = gloss_rgb + ((size_t)gy * SHELL_W + gx) * 3;
			float k = WINDOW_GLOSS * (255 - m) / 255.0f;
			d[(size_t)y * LABEL_H + x] = pack565((int)(gp[0] * k), (int)(gp[1] * k), (int)(gp[2] * k));
		}
	}
}

static void build_scrub(void) {
	scrub = plain(root);
	lv_obj_set_clickable(scrub, true);
	lv_obj_set_pos(scrub, (int)lroundf(dx(SCRUB_DX)), (int)lroundf(dy(SCRUB_DY)));
	lv_obj_set_size(scrub, (int)lroundf(SCRUB_DW * S), (int)lroundf(SCRUB_DH * S));
	lv_obj_add_event_cb(scrub, scrub_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(scrub, scrub_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(scrub, scrub_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(scrub, scrub_cb, LV_EVENT_PRESS_LOST, NULL);
	// A drag here is the scrub, not a swipe of the sheet or a scroll.
	lv_obj_set_gesture_bubble(scrub, false);
	lv_obj_set_scroll_chain(scrub, false);

	const int len = (int)lroundf(LINE_DLEN * S), thick = (int)lroundf(LINE_DTHICK * S) < 2 ? 2 : (int)lroundf(LINE_DTHICK * S);
	const float x = dx(LINE_DCX - LINE_DLEN / 2) - dx(SCRUB_DX);
	const float y0 = dy(LINE_DCY - ((LINES - 1) * LINE_DGAP + LINE_DTHICK) / 2) - dy(SCRUB_DY);
	for (int i = 0; i < LINES; i++) {
		line_obj[i] = plain(scrub);
		lv_obj_set_pos(line_obj[i], (int)lroundf(x), (int)lroundf(y0 + i * LINE_DGAP * S));
		lv_obj_set_size(line_obj[i], len, thick);
		lv_obj_set_style_bg_color(line_obj[i], lv_color_hex(LINE_TO_COME), 0);
		lv_obj_set_style_bg_opa(line_obj[i], LV_OPA_COVER, 0);
	}
}

// The reels as keys, nothing drawn: the top one skips on, the bottom one back
// (held sideways: right and left). Under the label's printed keys, which win
// where they overlap.
static void build_reel_keys(void) {
	const float cx = dx(225.7f), cy[2] = {dy(211.4f), dy(467.4f)};
	const int r = (int)lroundf(REEL_HIT * S);
	for (int k = 0; k < 2; k++) {
		lv_obj_t *hit = plain(root);
		key_btn[k == 0 ? K_NEXT_R : K_PREV_R] = hit;
		lv_obj_set_clickable(hit, true);
		lv_obj_set_pos(hit, (int)lroundf(cx) - r, (int)lroundf(cy[k]) - r);
		lv_obj_set_size(hit, 2 * r, 2 * r);
		lv_obj_set_style_radius(hit, LV_RADIUS_CIRCLE, 0);
		lv_obj_set_adv_hittest(hit, true); // round, not its square
		lv_obj_add_event_cb(hit, key_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(k == 0 ? K_NEXT_R : K_PREV_R));
	}
}

static void build_lyrics(void) {
	const int px = SHELL_X, py = SHELL_Y;
	lyr_panel = plain(root);
	lv_obj_set_clickable(lyr_panel, true); // presses here are the panel's, not the tape's
	lv_obj_set_pos(lyr_panel, px, py);
	lv_obj_set_size(lyr_panel, SHELL_W, SHELL_H);
	lv_obj_set_style_radius(lyr_panel, (int)(22 * S), 0);
	lv_obj_set_style_bg_color(lyr_panel, lv_color_hex(0x0E0C10), 0);
	lv_obj_set_style_bg_opa(lyr_panel, 220, 0); // 86%: no blur on the device, so a touch darker than the mockup
	lv_obj_set_style_border_width(lyr_panel, 1, 0);
	lv_obj_set_style_border_color(lyr_panel, lv_color_white(), 0);
	lv_obj_set_style_border_opa(lyr_panel, 20, 0);
	lv_obj_set_style_pad_top(lyr_panel, 10, 0);
	lv_obj_set_style_pad_hor(lyr_panel, 24, 0);
	lv_obj_set_style_pad_bottom(lyr_panel, 24, 0);
	lv_obj_set_style_pad_row(lyr_panel, 8, 0);
	lv_obj_set_flex_flow(lyr_panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_hidden(lyr_panel, true);

	lv_obj_t *head = plain(lyr_panel);
	lv_obj_set_size(head, lv_pct(100), 44);
	lyr_dot = plain(head);
	lv_obj_set_size(lyr_dot, 8, 8);
	lv_obj_set_style_radius(lyr_dot, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_opa(lyr_dot, LV_OPA_COVER, 0);
	lv_obj_align(lyr_dot, LV_ALIGN_LEFT_MID, 0, 0);
	lyr_head = text(head, font_lyr_head, KEY_DIM);
	lv_obj_set_style_text_opa(lyr_head, 153, 0);
	lv_obj_set_style_text_letter_space(lyr_head, 1, 0);
	lv_obj_set_width(lyr_head, SHELL_W - 48 - 16 - 48);
	lv_label_set_long_mode(lyr_head, LV_LABEL_LONG_MODE_DOTS);
	lv_obj_align(lyr_head, LV_ALIGN_LEFT_MID, 16, 0);
	lv_obj_t *close = plain(head);
	lv_obj_set_size(close, 44, 44);
	lv_obj_align(close, LV_ALIGN_RIGHT_MID, 10, 0);
	lv_obj_set_clickable(close, true);
	lv_obj_set_style_opa(close, LV_OPA_60, LV_STATE_PRESSED);
	lv_obj_add_event_cb(close, key_cb, LV_EVENT_CLICKED, (void *)(intptr_t)K_LYRICS);
	lv_obj_t *xi = lv_image_create(close);
	lv_image_set_src(xi, &icons[IC_CLOSE].dsc);
	lv_obj_set_style_image_recolor(xi, lv_color_hex(KEY_DIM), 0);
	lv_obj_set_style_image_recolor_opa(xi, LV_OPA_COVER, 0);
	lv_obj_set_style_image_opa(xi, 179, 0);
	lv_obj_center(xi);
	lv_obj_set_clickable(xi, false);

	lyr_view = lv_obj_create(lyr_panel);
	lv_obj_remove_style_all(lyr_view);
	lv_obj_set_width(lyr_view, lv_pct(100));
	lv_obj_set_flex_grow(lyr_view, 1);
	lv_obj_set_flex_flow(lyr_view, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(lyr_view, 18, 0);
	// room above the first line and below the last, so either can be centred
	lv_obj_set_style_pad_ver(lyr_view, SHELL_H / 2 - 60, 0);
	lv_obj_set_scroll_dir(lyr_view, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(lyr_view, LV_SCROLLBAR_MODE_OFF);
	lv_obj_add_event_cb(lyr_view, lyr_scroll_cb, LV_EVENT_SCROLL_BEGIN, NULL);
	lv_obj_set_gesture_bubble(lyr_view, false);

	lyr_note = lv_label_create(lyr_panel);
	lv_obj_set_ignore_layout(lyr_note, true);
	lv_obj_set_width(lyr_note, SHELL_W - 60);
	lv_label_set_long_mode(lyr_note, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_style_text_align(lyr_note, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_font(lyr_note, font_lyr, 0);
	lv_obj_set_style_text_color(lyr_note, lv_color_white(), 0);
	lv_obj_set_style_text_opa(lyr_note, 148, 0);
	lv_obj_center(lyr_note);
	lv_obj_set_hidden(lyr_note, true);

	lv_obj_t *bar = plain(lyr_panel);
	lv_obj_set_size(bar, lv_pct(100), 3);
	lv_obj_set_style_radius(bar, 2, 0);
	lv_obj_set_style_bg_color(bar, lv_color_white(), 0);
	lv_obj_set_style_bg_opa(bar, 31, 0);
	lyr_bar_fill = plain(bar);
	lv_obj_set_size(lyr_bar_fill, 0, 3);
	lv_obj_set_style_radius(lyr_bar_fill, 2, 0);
	lv_obj_set_style_bg_opa(lyr_bar_fill, LV_OPA_COVER, 0);
}

// The menu: the same dark panel as the words, the header and the close key
// the same, the player's entries down the middle in large centred type with a
// short rule between them. Filled each time it opens (tape_menu_take()).
static void menu_close_cb(lv_event_t *e) {
	(void)e;
	tape_menu_close();
}

static void build_menu(void) {
	menu_panel = plain(root);
	lv_obj_set_clickable(menu_panel, true); // presses here are the panel's, not the tape's
	lv_obj_set_pos(menu_panel, SHELL_X, SHELL_Y);
	lv_obj_set_size(menu_panel, SHELL_W, SHELL_H);
	lv_obj_set_style_radius(menu_panel, (int)(22 * S), 0);
	lv_obj_set_style_bg_color(menu_panel, lv_color_hex(0x0E0C10), 0);
	lv_obj_set_style_bg_opa(menu_panel, 220, 0);
	lv_obj_set_style_border_width(menu_panel, 1, 0);
	lv_obj_set_style_border_color(menu_panel, lv_color_white(), 0);
	lv_obj_set_style_border_opa(menu_panel, 20, 0);
	lv_obj_set_style_pad_top(menu_panel, 10, 0);
	lv_obj_set_style_pad_hor(menu_panel, 24, 0);
	lv_obj_set_style_pad_bottom(menu_panel, 24, 0);
	lv_obj_set_flex_flow(menu_panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_hidden(menu_panel, true);
	// A tap on the panel away from an entry puts it away, as the popover's veil would.
	lv_obj_add_event_cb(menu_panel, menu_close_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *head = plain(menu_panel);
	lv_obj_set_size(head, lv_pct(100), 44);
	menu_dot = plain(head);
	lv_obj_set_size(menu_dot, 8, 8);
	lv_obj_set_style_radius(menu_dot, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_opa(menu_dot, LV_OPA_COVER, 0);
	lv_obj_align(menu_dot, LV_ALIGN_LEFT_MID, 0, 0);
	menu_head = text(head, font_lyr_head, KEY_DIM);
	lv_obj_set_style_text_opa(menu_head, 153, 0);
	lv_obj_set_style_text_letter_space(menu_head, 1, 0);
	lv_obj_set_width(menu_head, SHELL_W - 48 - 16 - 48);
	lv_label_set_long_mode(menu_head, LV_LABEL_LONG_MODE_DOTS);
	lv_obj_align(menu_head, LV_ALIGN_LEFT_MID, 16, 0);
	lv_obj_t *close = plain(head);
	lv_obj_set_size(close, 44, 44);
	lv_obj_align(close, LV_ALIGN_RIGHT_MID, 10, 0);
	lv_obj_set_clickable(close, true);
	lv_obj_set_style_opa(close, LV_OPA_60, LV_STATE_PRESSED);
	lv_obj_add_event_cb(close, menu_close_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *xi = lv_image_create(close);
	lv_image_set_src(xi, &icons[IC_CLOSE].dsc);
	lv_obj_set_style_image_recolor(xi, lv_color_hex(KEY_DIM), 0);
	lv_obj_set_style_image_recolor_opa(xi, LV_OPA_COVER, 0);
	lv_obj_set_style_image_opa(xi, 179, 0);
	lv_obj_center(xi);
	lv_obj_set_clickable(xi, false);

	menu_list = plain(menu_panel);
	lv_obj_set_width(menu_list, lv_pct(100));
	lv_obj_set_flex_grow(menu_list, 1);
	lv_obj_set_flex_flow(menu_list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(menu_list, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	// as much below the entries as the header takes above, so they sit in the middle
	lv_obj_t *foot = plain(menu_panel);
	lv_obj_set_size(foot, lv_pct(100), 44);
}

static void menu_item_cb(lv_event_t *e) {
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	if (i < 0 || i >= menu_count) {
		return;
	}
	popover_item_t item = menu_items[i];
	tape_menu_close(); // as the popover does: shut first, then the action
	if (item.action) {
		item.action(item.user);
	}
}

static void menu_fill(void) {
	lv_obj_clean(menu_list);
	for (int i = 0; i < menu_count; i++) {
		if (i > 0) {
			lv_obj_t *rule = plain(menu_list);
			lv_obj_set_size(rule, 40, 1);
			lv_obj_set_style_bg_color(rule, lv_color_white(), 0);
			lv_obj_set_style_bg_opa(rule, 36, 0);
		}
		lv_obj_t *row = plain(menu_list);
		lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
		lv_obj_set_style_min_height(row, 64, 0);
		lv_obj_set_style_pad_ver(row, 8, 0);
		lv_obj_set_clickable(row, true);
		lv_obj_set_style_opa(row, LV_OPA_60, LV_STATE_PRESSED);
		lv_obj_add_event_cb(row, menu_item_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
		lv_obj_t *l = text(row, font_menu, 0xF2F2F4);
		lv_obj_set_width(l, lv_pct(100));
		lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
		lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
		const char *words = tr(menu_items[i].label);
		if (menu_items[i].checked) {
			lv_label_set_text_fmt(l, "%s  " LV_SYMBOL_OK, words);
		} else {
			lv_label_set_text(l, words);
		}
		lv_obj_center(l);
		lv_obj_set_clickable(l, false);
	}
}

bool tape_menu_take(lv_obj_t *anchor, const popover_item_t *items, int count) {
	if (!ready || !shown || !anchor || anchor != key_btn[K_MENU] || !menu_panel || !items || count <= 0) {
		return false;
	}
	if (count > MENU_MAX) {
		count = MENU_MAX;
	}
	memcpy(menu_items, items, (size_t)count * sizeof(items[0]));
	menu_count = count;
	menu_fill();
	if (lyr_open) {
		tape_lyrics_show(false);
	}
	char head[600];
	head_text(head, sizeof(head));
	lv_label_set_text(menu_head, head);
	lv_obj_set_style_bg_color(menu_dot, lv_color_hex(key_color()), 0);
	menu_open = true;
	lv_obj_set_hidden(menu_panel, false);
	spin_sync();
	return true;
}

void tape_menu_close(void) {
	if (!menu_open) {
		return;
	}
	menu_open = false;
	if (menu_panel) {
		lv_obj_set_hidden(menu_panel, true);
	}
	spin_sync();
}

bool tape_menu_shown(void) { return ready && menu_open; }

static lv_obj_t *key_make(lv_obj_t *row, int k, int w, int h) {
	lv_obj_t *b = plain(row);
	key_btn[k] = b;
	lv_obj_set_size(b, w, h);
	lv_obj_set_clickable(b, true);
	lv_obj_add_event_cb(b, key_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
	lv_obj_set_style_opa(b, LV_OPA_60, LV_STATE_PRESSED);
	key_icon[k] = lv_image_create(b);
	lv_obj_center(key_icon[k]);
	lv_obj_set_clickable(key_icon[k], false);
	return b;
}

// The five keys, the width of the screen between them, each the full height
// of the row: easy to hit without looking.
static void build_keys(void) {
	// The touch areas of the keys printed on the label: placed where the print
	// ends up, when it is made.
	static const int printed[] = {K_LYRICS, K_MENU, K_PLAY_L, K_SHUF_L, K_REP_L};
	for (size_t n = 0; n < sizeof(printed) / sizeof(printed[0]); n++) {
		int k = printed[n];
		lv_obj_t *hit = plain(root);
		key_btn[k] = hit;
		lv_obj_set_clickable(hit, true);
		lv_obj_set_size(hit, 1, 1);
		lv_obj_add_event_cb(hit, key_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
	}
	if (!L->row) {
		return;
	}
	const int row_w = screen_w - 2 * ROW_SIDE, row_y = screen_h - ROW_BOTTOM - ROW_H;
	lv_obj_t *row = plain(root);
	lv_obj_set_size(row, row_w, ROW_H);
	lv_obj_set_pos(row, ROW_SIDE, row_y);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	for (int k = K_SHUFFLE; k <= K_REPEAT; k++) {
		key_make(row, k, row_w / 5, ROW_H);
	}

	lv_obj_t *rule = plain(root);
	lv_obj_set_size(rule, row_w, 1);
	lv_obj_set_pos(rule, ROW_SIDE, row_y);
	lv_obj_set_style_bg_color(rule, lv_color_white(), 0);
	lv_obj_set_style_bg_opa(rule, 20, 0); // 8%

}

static lv_obj_t *tape_parent;

// Everything that belongs to a layout, made.
static bool tape_build(void) {
	if (!load_art() || !load_fonts()) {
		fprintf(stderr, "tape: art or fonts missing, the stock player stays\n");
		return false;
	}
	const int w = screen_w, h = screen_h;
	lab = malloc((size_t)LABEL_W * LABEL_H * 3);
	if (!lab || !pic_alloc(&pic_base, w, h, LV_COLOR_FORMAT_RGB565) ||
		!pic_alloc(&pic_label, LABEL_H + 2 * SHADOW_M, LABEL_W + 2 * SHADOW_M, LV_COLOR_FORMAT_RGB565A8) ||
		!pic_alloc(&pic_window, LABEL_H, LABEL_W, LV_COLOR_FORMAT_RGB565) ||
		!pic_alloc(&pic_disc[0], DISC, DISC, LV_COLOR_FORMAT_RGB565A8) ||
		!pic_alloc(&pic_disc[1], DISC, DISC, LV_COLOR_FORMAT_RGB565A8) ||
		!pic_alloc(&pic_hub, HUB, HUB, LV_COLOR_FORMAT_ARGB8888)) {
		fprintf(stderr, "tape: out of memory\n");
		return false;
	}
	build_stage();
	if (!pic_alloc(&pic_strip, strip_v1 - strip_v0, strip_u1 - strip_u0, LV_COLOR_FORMAT_RGB565)) {
		return false;
	}

	root = lv_obj_create(tape_parent);
	lv_obj_remove_style_all(root);
	lv_obj_set_size(root, w, h);
	lv_obj_set_pos(root, 0, 0);
	lv_obj_set_style_bg_color(root, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(root, false);
	lv_obj_set_clickable(root, true);
	// Pushing the tape off to the right puts the player away, as on the sleeve.
	player_sheet_attach_drag(root, false);
	// Below the strip at the top of the sheet that pulls the control centre down.
	lv_obj_move_to_index(root, root_index);

	const float cx = dx(225.7f), cy[2] = {dy(211.4f), dy(467.4f)};
	img_base = image_at(root, &pic_base, 0, 0);
	for (int k = 0; k < 2; k++) {
		img_disc[k] = image_at(root, &pic_disc[k], (int)lroundf(cx - DISC / 2.0f), (int)lroundf(cy[k] - DISC / 2.0f));
	}
	for (int k = 0; k < 2; k++) {
		img_hub[k] = image_at(root, &pic_hub, (int)lroundf(cx - HUB / 2.0f), (int)lroundf(cy[k] - HUB / 2.0f));
		lv_image_set_pivot(img_hub[k], HUB / 2, HUB / 2);
		lv_image_set_antialias(img_hub[k], true);
	}
	img_label = image_at(root, &pic_label, LABEL_X - SHADOW_M, LABEL_Y - SHADOW_M);
	img_strip = image_at(root, &pic_strip, LABEL_X + strip_v0, LABEL_Y + (LABEL_W - strip_u1));
	img_window = image_at(root, &pic_window, LABEL_X, LABEL_Y);
	lv_obj_set_style_blend_mode(img_window, LV_BLEND_MODE_ADDITIVE, 0);

	build_reel_keys();
	build_scrub();
	build_window_gloss();
	build_keys();
	build_lyrics(); // last: over everything but the row, which sits outside it
	build_menu();

	compose_base();
	tint_hub();
	reels_update(true);
	return true;
}

static void pic_free(pic_t *p) {
	if (p->buf) {
		lv_image_cache_drop(&p->dsc);
		free(p->buf);
	}
	memset(p, 0, sizeof(*p));
}

// Everything that belongs to a layout, undone, so the other can be made.
static void tape_teardown(void) {
	if (lyr_view) {
		lv_anim_delete(lyr_view, lyr_scroll_exec);
	}
	if (root) {
		lv_obj_delete(root);
	}
	if (stage) {
		lv_obj_delete(stage);
	}
	root = stage = NULL;
	img_base = img_label = img_strip = img_window = NULL;
	img_disc[0] = img_disc[1] = img_hub[0] = img_hub[1] = NULL;
	scrub = NULL;
	memset(line_obj, 0, sizeof(line_obj));
	memset(key_icon, 0, sizeof(key_icon));
	memset(key_btn, 0, sizeof(key_btn));
	title_strip = play_sq = play_ic = lbl_title = lbl_album = lbl_index = NULL;
	artist_strip = lbl_artist = lbl_time = lbl_batt = lbl_clock = NULL;
	shuf_l = shuf_ic = rep_l = rep_ic = lyr_l = lyr_ic = menu_l = menu_ic = NULL;
	menu_panel = menu_head = menu_dot = menu_list = NULL;
	menu_open = false;
	menu_count = 0;
	clock_text[0] = batt_text[0] = 0;
	lyr_panel = lyr_head = lyr_dot = lyr_view = lyr_note = lyr_bar_fill = NULL;
	free(lyr_ms);
	lyr_ms = NULL;
	lyr_count = 0;
	lyr_open = false;
	lyr_lit = -2;

	pic_free(&pic_base);
	pic_free(&pic_label);
	pic_free(&pic_strip);
	pic_free(&pic_window);
	pic_free(&pic_disc[0]);
	pic_free(&pic_disc[1]);
	pic_free(&pic_hub);
	for (int i = 0; i < IC_COUNT; i++) {
		pic_free(&icons[i]);
	}
	stbi_image_free(shell_rgb);
	stbi_image_free(gloss_rgb);
	stbi_image_free(mask_a);
	stbi_image_free(shadow_a);
	stbi_image_free(hub_rgba);
	shell_rgb = gloss_rgb = mask_a = shadow_a = hub_rgba = NULL;
	free(lab);
	lab = NULL;
	free(disc_d16);
	free(disc_dark);
	disc_d16 = NULL;
	disc_dark = NULL;
	for (size_t i = 0; i < sizeof(glyph_px) / sizeof(glyph_px[0]); i++) {
		free(glyph_px[i]);
		glyph_px[i] = NULL;
	}
	free(time_buf);
	time_buf = NULL;
	lv_font_t **fonts[] = {&font_a, &font_title, &font_mono_s, &font_artist, &font_mono,
						   &font_lyr_now, &font_lyr, &font_lyr_head, &font_menu};
	for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
		if (*fonts[i]) {
			lv_freetype_font_delete(*fonts[i]);
			*fonts[i] = NULL;
		}
	}
	r_drawn[0] = r_drawn[1] = -1;
	time_text[0] = 0;
	lk_shuf = lk_rep = lk_lyr = -1;
	lk_color = 0;
}

static bool key_row_setting(void) { return config_get_bool("tape", "key_row", false); }

static bool enabled_setting(void) { return config_get_bool("tape", "enabled", false); }

// Builds the tape and puts it over the stock page. False (nothing built) when
// the panel is too small or the art or fonts are missing.
static bool tape_start(void) {
	L = &LAYOUTS[key_row_setting() ? 1 : 0];
	for (int i = 0; i < 2; i++) {
		const layout_t *l = &LAYOUTS[i];
		if (screen_w < l->shell_x + l->shell_w || screen_h < l->shell_y + l->shell_h + (l->row ? ROW_H + ROW_BOTTOM : 0)) {
			fprintf(stderr, "tape: a %dx%d panel is too small for the tape\n", screen_w, screen_h);
			return false;
		}
	}
	if (!tape_build()) {
		tape_teardown();
		return false;
	}
	ready = true;
	tint_amt = 0;
	status_refresh(); // the time and battery, before the title strip is first printed
	tape_set_track(tr("player_no_track_loaded"), "", "", 0, 0, false);
	keys_paint();

	// The timers are made once and live on; they do nothing while the tape is off.
	if (!spin_timer) {
		spin_timer = lv_timer_create(spin_cb, LV_DEF_REFR_PERIOD, NULL);
		lv_timer_pause(spin_timer);
		// Nothing turns in the dark; spin_sync() starts it again with the screen.
		power_pause_in_standby(spin_timer);
		status_timer = lv_timer_create(status_cb, 5000, NULL);
		power_slow_in_standby(status_timer, 60000);
		ahead_timer = lv_timer_create(ahead_cb, 100, NULL);
		lv_timer_pause(ahead_timer);
	}

	shown = true;
	for (int i = 0; stock_objs[i]; i++) {
		lv_obj_set_hidden(stock_objs[i], true);
	}
	printf("tape: ready (%s)\n", L->dir);
	return true;
}

bool tape_init(lv_obj_t *parent, int w, int h, const tape_actions_t *actions, lv_obj_t *const *stock) {
	screen_w = w;
	screen_h = h;
	tape_parent = parent;
	root_index = (int)lv_obj_get_child_count(parent);
	if (actions) {
		act = *actions;
	}
	for (int i = 0; stock && stock[i] && i < (int)(sizeof(stock_objs) / sizeof(stock_objs[0])) - 1; i++) {
		stock_objs[i] = stock[i];
	}
	if (!enabled_setting()) {
		printf("tape: off (Settings > Appearance > Tape Now Playing)\n");
		return false;
	}
	return tape_start();
}

bool tape_enabled(void) { return enabled_setting(); }

// Settings > Appearance > Tape Now Playing: the tape made, or taken away, at
// once. Switched on, the player is asked to push the track, cover and progress
// again; switched off, the stock page comes back and the tape's memory is freed.
void tape_set_enabled(bool on) {
	config_set_bool("tape", "enabled", on);
	if (!tape_parent || on == ready) {
		return;
	}
	if (on) {
		// Nothing of the last time the tape was up carries over.
		last_title[0] = 0;
		cover_now = NULL;
		cover_from_kept = false;
		label_cover_pending = false;
		scrubbing = false;
		playing = false;
		tone = 0;
		if (!tape_start()) {
			fprintf(stderr, "tape: could not be started; the stock player stays\n");
			config_set_bool("tape", "enabled", false);
			back_btn_sync_visibility();
			return;
		}
		if (act.resync) {
			act.resync();
		}
		spin_sync();
	} else {
		if (spin_timer) {
			lv_timer_pause(spin_timer);
		}
		if (ahead_timer) {
			lv_timer_pause(ahead_timer);
		}
		spinning = false;
		ready = false;
		shown = false;
		tape_teardown();
		for (int i = 0; stock_objs[i]; i++) {
			lv_obj_set_hidden(stock_objs[i], false);
		}
	}
	back_btn_sync_visibility();
}

bool tape_key_row(void) { return key_row_setting(); }

// Settings > Appearance > Tape key row: the other layout, made at once, with
// the track, the cover and the place in it carried over.
void tape_set_key_row(bool on) {
	config_set_bool("tape", "key_row", on);
	if (!ready || L == &LAYOUTS[on ? 1 : 0]) {
		return;
	}
	bool was_live = live, was_playing = playing;
	double pos = pos_now, total = total_now;
	char title[256], artist[256], album[256], index[24];
	snprintf(title, sizeof(title), "%s", last_title);
	snprintf(artist, sizeof(artist), "%s", last_artist);
	snprintf(album, sizeof(album), "%s", last_album);
	snprintf(index, sizeof(index), "%s", last_index);
	uint32_t was_tone = tone;
	bool had_cover = cover_now != NULL;
	cover_from_kept = false; // what is up is carried over as it is

	if (spinning) {
		spin_angle = angle_now();
		spinning = false;
		lv_timer_pause(spin_timer);
	}
	tape_teardown();
	L = &LAYOUTS[on ? 1 : 0];
	ready = false;
	if (!tape_build()) {
		// Back to the layout that was working.
		tape_teardown();
		L = &LAYOUTS[on ? 0 : 1];
		if (!tape_build()) {
			fprintf(stderr, "tape: could not be made again; the stock player is back\n");
			tape_teardown();
			for (int i = 0; stock_objs[i]; i++) {
				lv_obj_set_hidden(stock_objs[i], false);
			}
			shown = false;
			back_btn_sync_visibility();
			return;
		}
	}
	ready = true;
	playing = was_playing;
	status_refresh();
	last_title[0] = 0; // so the label is made again whatever it says
	tape_set_track_raw(title, artist, album, index, was_live);
	tape_set_cover(had_cover ? &cover_copy : NULL, was_tone);
	tape_set_progress(pos, total);
	keys_paint();
	spin_sync();
	printf("tape: now %s\n", L->dir);
}

bool tape_ready(void) { return ready; }
bool tape_shown(void) { return ready && shown; }

// ---------------------------------------------------------------------------
// From the player
// ---------------------------------------------------------------------------

// "TITLE · ARTIST", in capitals: the head of the words' panel and the menu's.
static void head_text(char *head, size_t size) {
	size_t n = 0;
	const char *parts[2] = {last_title, last_artist};
	for (int k = 0; k < 2; k++) {
		if (!parts[k][0]) {
			continue;
		}
		if (n && n + 5 < size) {
			n += (size_t)snprintf(head + n, size - n, " · ");
		}
		for (const char *p = parts[k]; *p && n + 1 < size; p++) {
			unsigned char c = (unsigned char)*p;
			head[n++] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
		}
		head[n] = 0;
	}
	head[n] = 0;
}

static void lyr_head_text(void) {
	if (!lyr_head) {
		return;
	}
	char head[600];
	head_text(head, sizeof(head));
	lv_label_set_text(lyr_head, head);
}

void tape_set_track(const char *title, const char *artist, const char *album, int index, int count, bool is_live) {
	if (!ready) {
		return;
	}
	live = is_live;
	char upper[256];
	size_t n = 0;
	for (const char *p = album ? album : ""; *p && n + 1 < sizeof(upper); p++) {
		unsigned char c = (unsigned char)*p;
		upper[n++] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
	}
	upper[n] = 0;
	char idx[24] = "";
	if (live) {
		snprintf(idx, sizeof(idx), "LIVE");
	} else if (index > 0 && count > 0) {
		snprintf(idx, sizeof(idx), "%02d / %02d", index, count);
	} else if (index > 0) {
		snprintf(idx, sizeof(idx), "%02d", index);
	}
	tape_set_track_raw(title, artist, upper, idx, is_live);
}

static void tape_set_track_raw(const char *title, const char *artist, const char *upper, const char *idx, bool is_live) {
	live = is_live;
	title = title ? title : "";
	artist = artist ? artist : "";
	bool same = !strcmp(title, last_title) && !strcmp(artist, last_artist) && !strcmp(upper, last_album) &&
				!strcmp(idx, last_index);
	snprintf(last_title, sizeof(last_title), "%s", title);
	snprintf(last_artist, sizeof(last_artist), "%s", artist);
	snprintf(last_album, sizeof(last_album), "%s", upper);
	snprintf(last_index, sizeof(last_index), "%s", idx);

	lv_label_set_text(lbl_title, title);
	lv_label_set_text(lbl_album, upper);
	lv_obj_set_hidden(lbl_album, upper[0] == 0);
	lv_label_set_text(lbl_index, idx);
	lv_obj_set_hidden(lbl_index, idx[0] == 0);
	lv_label_set_text(lbl_artist, artist);
	lyr_head_text();
	scrubbing = false;
	pos_now = 0;
	total_now = 0;
	time_text[0] = 0;
	tape_set_progress(0, 0);
	if (!same || label_cover_pending) {
		label_cover_pending = false;
		rebuild_label();
		keys_paint(); // the colour of the keys, when a kept cover went up
	}
}

void tape_set_cover(const cover_image_t *cover, uint32_t cover_tone) {
	if (!ready) {
		return;
	}
	if (cover != &cover_copy && cover && cover->dsc.data && cover->dsc.header.w > 0) {
		ahead_w = (int)cover->dsc.header.w;
		ahead_h = (int)cover->dsc.header.h;
	}
	// Already up from what the tape kept: nothing to do if it is the same.
	if (cover != &cover_copy && cover_from_kept) {
		bool same;
		if (!cover || !cover->dsc.data) {
			same = cover_now == NULL;
		} else {
			size_t size = (size_t)cover->dsc.header.stride * cover->dsc.header.h;
			same = cover_now && cover_tone == tone && cover_copy.dsc.header.w == cover->dsc.header.w &&
				   cover_copy.dsc.header.h == cover->dsc.header.h &&
				   cover_copy.dsc.header.stride == cover->dsc.header.stride &&
				   !memcmp(cover_copy.pixels, cover->dsc.data, size);
		}
		cover_from_kept = false;
		if (same) {
			ahead_ask();
			return;
		}
	}
	if (cover == &cover_copy) {
		cover_now = cover_copy.pixels ? &cover_copy : NULL; // a relayout: already ours
	} else {
		cover_now = NULL;
	}
	if (cover != &cover_copy && cover && cover->dsc.data && cover->dsc.header.cf == LV_COLOR_FORMAT_RGB565 && cover->dsc.header.w > 0 &&
		cover->dsc.header.h > 0) {
		size_t size = (size_t)cover->dsc.header.stride * cover->dsc.header.h;
		if (size > cover_copy_size) {
			free(cover_copy.pixels);
			cover_copy.pixels = malloc(size);
			cover_copy_size = cover_copy.pixels ? size : 0;
		}
		if (cover_copy.pixels) {
			memcpy(cover_copy.pixels, cover->dsc.data, size);
			cover_copy.dsc = cover->dsc;
			cover_copy.dsc.data = cover_copy.pixels;
			cover_copy.dsc.data_size = (uint32_t)size;
			cover_now = &cover_copy;
		}
	}
	tone = cover_now ? cover_tone : 0;
	set_tint_from_tone();
	compose_base();
	tint_hub();
	reels_update(true);
	rebuild_label();
	keys_paint();
	ahead_ask();
}

void tape_set_progress(double position, double total) {
	if (!ready || scrubbing) {
		return; // the finger has the lines; the poll waits
	}
	pos_now = position;
	total_now = total;
	set_time_text(position);
	if (shown) {
		lines_update();
		reels_update(false);
	}
	if (lyr_open && lyr_bar_fill) {
		float p = shown_progress();
		lv_obj_set_width(lyr_bar_fill, lv_pct((int)(p * 100)));
	}
}

void tape_set_playing(bool on) {
	if (!ready) {
		return;
	}
	if (on != playing) {
		playing = on;
		keys_paint(); // the row and the label's square
	}
	spin_sync();
}
