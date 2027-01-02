#include "coverflow.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl/src/misc/cache/instance/lv_image_cache.h"

#include "src/gui/extras/screenlock.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/nowplaying/ipodview.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/nowplaying/playermenu.h"
#include "src/gui/settings/screensaver.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/ipodmarks.h"
#include "src/gui/time/timepage.h"
#include "src/gui/video/videoplayer_ui.h"
#include "src/system/audio/usbdac.h"
#include "src/system/bluetooth/btreceiver.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/decode/decode.h"
#include "src/system/device/power.h"
#include "src/system/library/library.h"
#include "src/system/net/wifitransfer.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playlist.h"

// The iPod nano's Cover Flow, on a player lying on its side with its port to the
// right. Nothing of it is made of LVGL objects: every frame is worked out here,
// pixel by pixel, in one buffer that LVGL then shows. Coordinates are those of
// the picture as it is looked at, 320 x 240; column() turns them.
//
// Lying down, a column of the picture is a row of the panel. A cover turned about
// its upright axis is made of whole columns, each squeezed by one amount, so the
// pictures are kept column by column as well: both sides run through memory in
// order.
//
// All distances and colours were measured off a photograph and a film of the
// original.

#define VIEW_W 320
#define VIEW_H 240
#define ONE 65536

// ---- the row of covers
#define COVER 128
#define COVER_MID_X 160
#define COVER_MID_Y 105
#define LEAN_DEG 68.5f	 // how far those at the sides are turned
#define LEAN_BACK 52.7f	 // and how far back they stand
#define EYE 298.0f		 // the eye, from the middle cover
#define FIRST_APART 79.5f // from the middle to the one beside it
#define NEXT_APART 28.0f  // and from that to each after it
#define SIDES 5			  // worked out on either side; the last is out of sight
#define MIRROR_H 46		  // the reflection, until nothing is left of it
#define MIRROR_TOP 97	  // and what there is of it at its edge, of 256

// ---- the back of a cover
#define PANEL_X 32
#define PANEL_Y 27
#define PANEL_W 256
#define PANEL_H 240 // runs out of the picture when it lies flat
#define HEAD_H 45
#define ROW_H 24
#define ROWS_SEEN 7
#define FLIP_EYE 180.0f
#define NAME_X 11
#define TIME_RIGHT 244
#define NAME_GAP 8
#define ROW_BASE 17

// ---- how long things take
#define STEP_TAU 95.0f // a step is as good as done in three of these
#define FLIP_MS 650
#define ENTER_MS 700
#define ENTER_MIX_MS 350
#define CAPTION_MS 200
#define LEAVE_MS 200
#define STREAK_GAP_MS 220 // a key held down repeats faster than this
#define LETTER_STREAK 6
#define LETTER_MS 500
#define BAR_SHOWN_MS 900
#define MARQUEE_WAIT_MS 1500
#define MARQUEE_PX_S 30
#define FRAME_MS 16
#define MARQUEE_MS 40
#define WAIT_MS 60
#define IDLE_MS 1000

#define CAPTION_EDGE 10
#define TITLE_BASE 205
#define ARTIST_BASE 225
#define BAND_Y 190 // the strip the title runs through
#define BAND_H 20

#define WINDOW 32
#define FACES 16
#define ASKED_MAX 4
#define TRACKS_MAX 999

typedef struct {
	const uint16_t *px; // column after column
	int w, h;
	bool levels; // followed by itself at a half and a quarter of the width
} picture_t;

typedef struct {
	int w, h;
	uint8_t *a; // column after column; NULL: nothing to draw
} mask_t;

typedef struct {
	int index; // of the album, -1 free
	bool settled, asked, has;
	uint16_t *px;
} face_t;

typedef struct {
	char name[256], path[512], artist[192];
} album_t;

typedef struct {
	char *name, *path;
} track_t;

// The lengths of one album's songs, read from the files by a thread of its own.
typedef struct {
	atomic_int refs, done;
	atomic_bool stop;
	int count;
	char **paths;
	int *seconds;
} lengths_t;

typedef enum { MODE_COVERS, MODE_LIST } mode_t_;

static bool usable, turned;
static lv_obj_t *root, *image;
static lv_obj_t *stage, *plate, *plate_label, *bar, *bar_title;
static ipodmarks_t marks;
static ipodmarks_status_t bar_shown;
static bool bar_known;
static lv_timer_t *beat;

static bool is_open, leaving;
static mode_t_ mode;

static lv_draw_buf_t *frame;
static uint16_t *bar_px, *under_px, *panel_px, *face_px, *blank_px;
static face_t faces[FACES];

static library_index_t *albums;
static int album_count;
static album_t *window_rows;
static int window_first = -1, window_count;

static float pos;
static int target;
static bool open_back; // turn the middle cover over once it is there

static uint32_t beat_at, streak_at, letter_until;
static int streak;

typedef struct {
	int index;
	mask_t title, artist;
} caption_t;
static caption_t caption, caption_was;
static uint32_t caption_at, caption_rest_at;
static mask_t letter_mask;
static char letter_shown;

static float flip; // 0 the cover, 1 its back
static uint32_t flip_ms; // of its own time: a frame that took long does not skip what it should have shown
static bool flip_new;
static bool flipping;

static library_index_t *back_ix;
static char back_album[256];
static track_t *tracks;
static int track_count, chosen, top_row;
static int playing_track = -1;
static mask_t head_title, head_artist;
typedef struct {
	int index, seconds;
	bool whole;
	mask_t name, time;
} rowtext_t;
static rowtext_t rowtexts[ROWS_SEEN + 2];
static lengths_t *lengths;
static int lengths_seen;
static uint32_t scrolled_at, chosen_at;
static float list_drag; // pixels a finger has pulled the list by

typedef enum { ENTER_NONE, ENTER_PAGE, ENTER_PLAYER } enter_t;
static enter_t enter;
static uint32_t enter_at;
static const uint16_t *before; // the screen as it was

static bool dirty_all, dirty_panel, dirty_band;

static void beat_soon(void);
static void finish_close(void);

// ---------------------------------------------------------------------------
// Pixels
// ---------------------------------------------------------------------------

// The port is at the player's lower edge. With that edge to the right the panel's
// top is on the left and its right side is up.
static inline uint16_t *column(int x, int *step) {
	int pitch = (int)(frame->header.stride / 2);
	uint16_t *base = (uint16_t *)(void *)frame->data;
	if (turned) {
		*step = 1;
		return base + (VIEW_W - 1 - x) * pitch;
	}
	*step = -1;
	return base + x * pitch + VIEW_H - 1;
}

static void touched_area(int x1, int y1, int x2, int y2) {
	lv_area_t a = turned ? (lv_area_t){y1, VIEW_W - 1 - x2, y2, VIEW_W - 1 - x1}
						 : (lv_area_t){VIEW_H - 1 - y2, x1, VIEW_H - 1 - y1, x2};
	lv_obj_invalidate_area(image, &a);
}

static inline uint16_t rgb(uint32_t c) {
	return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x001f));
}

static uint16_t rgb_between(uint32_t a, uint32_t b, int i, int n) {
	int r = (int)(a >> 16 & 255) + ((int)(b >> 16 & 255) - (int)(a >> 16 & 255)) * i / n;
	int g = (int)(a >> 8 & 255) + ((int)(b >> 8 & 255) - (int)(a >> 8 & 255)) * i / n;
	int l = (int)(a & 255) + ((int)(b & 255) - (int)(a & 255)) * i / n;
	return rgb((uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)l);
}

// `w` of 32 parts of `b`, the rest of `a`.
static inline uint16_t mix(uint16_t a, uint16_t b, unsigned w) {
	uint32_t x = (a | (uint32_t)a << 16) & 0x07e0f81f, y = (b | (uint32_t)b << 16) & 0x07e0f81f;
	x = (x + (((y - x) * w) >> 5)) & 0x07e0f81f;
	return (uint16_t)(x | x >> 16);
}

static inline uint16_t half_of(uint16_t a, uint16_t b) {
	return (uint16_t)(((a & 0xf7de) >> 1) + ((b & 0xf7de) >> 1) + (a & b & 0x0821));
}

// What a white floor gives back of a colour.
static inline uint16_t pale(uint16_t c, int w) {
	int r = 31 - (((31 - (c >> 11)) * w + 128) >> 8);
	int g = 63 - (((63 - (c >> 5 & 63)) * w + 128) >> 8);
	int b = 31 - (((31 - (c & 31)) * w + 128) >> 8);
	return (uint16_t)(r << 11 | g << 5 | b);
}

static int mirror_share(int k) { return k < 0 || k >= MIRROR_H ? 0 : MIRROR_TOP * (MIRROR_H - k) / MIRROR_H; }

// One column of a cover from `top` to `foot`, and its reflection under it. `src`
// holds `h` pixels; `share` of 32 is how much of the column the cover takes.
static void cover_column(int x, const uint16_t *src, int h, float top, float foot, unsigned share, bool mirror) {
	int dy;
	uint16_t *col = column(x, &dy);
	float scale = (float)h / (foot - top);
	int32_t step = (int32_t)(scale * ONE);
	int y0 = (int)floorf(top + 0.02f), y1 = (int)ceilf(foot - 0.02f);
	int first = LV_MAX(y0, 0), last = LV_MIN(y1, VIEW_H);
	int32_t v = (int32_t)(((float)first + 0.5f - top) * scale * ONE) - ONE / 2;
	const int32_t end = (h - 1) * ONE;
	bool plain = step > ONE - 40 && step < ONE + 40;
	for (int y = first; y < last; y++, v += step) {
		int32_t at = v < 0 ? 0 : v > end ? end : v;
		uint16_t c;
		if (plain) {
			c = src[(at + ONE / 2) >> 16];
		} else {
			int i = at >> 16;
			c = i + 1 < h ? mix(src[i], src[i + 1], (unsigned)(at >> 11) & 31) : src[i];
		}
		unsigned w = share;
		if (y == y0) {
			w = (unsigned)((float)w * LV_MIN((float)(y0 + 1) - top, 1.0f) + 0.5f);
		} else if (y == y1 - 1) {
			w = (unsigned)((float)w * LV_MIN(foot - (float)(y1 - 1), 1.0f) + 0.5f);
		}
		uint16_t *p = col + y * dy;
		*p = w >= 32 ? c : mix(*p, c, w);
	}
	if (!mirror) {
		return;
	}
	int from = (int)floorf(foot + 0.5f);
	v = (int32_t)(((float)h - ((float)from + 0.5f - foot) * scale) * ONE) - ONE / 2;
	for (int k = 0, y = from; k < MIRROR_H && y < VIEW_H; k++, y++, v -= step) {
		int32_t at = v < 0 ? 0 : v > end ? end : v;
		uint16_t c = pale(src[(at + ONE / 2) >> 16], mirror_share(k));
		uint16_t *p = col + y * dy;
		*p = share >= 32 ? c : mix(*p, c, share);
	}
}

// A picture of half size `hw` x `hh` about (cx, cy), turned by the angle whose
// cosine and sine are given -- with a positive sine its left edge is the near one
// -- and standing `back` behind the plane that is seen at its own size.
static void draw_turned(const picture_t *pic, float cx, float cy, float hw, float hh, float cosine, float sine,
						float back, float eye, bool mirror) {
	if (cosine < 0.02f) {
		return; // on edge
	}
	float left = cx - hw * cosine * eye / (eye + back - hw * sine);
	float right = cx + hw * cosine * eye / (eye + back + hw * sine);
	int x0 = LV_MAX((int)floorf(left + 0.02f), 0), x1 = LV_MIN((int)ceilf(right - 0.02f), VIEW_W);
	float per = (float)pic->w / (2 * hw);
	for (int x = x0; x < x1; x++) {
		float dx = LV_CLAMP(left, (float)x + 0.5f, right) - cx;
		float under = cosine * eye - dx * sine;
		float u = dx * (eye + back) / under;
		float size = eye / (eye + back + u * sine);
		float share = LV_MIN((float)(x + 1) - left, right - (float)x);
		// How many of its columns fall into this one.
		float many = (eye + back) * cosine * eye / (under * under) * per;
		float at = (u + hw) * per;
		const uint16_t *src = pic->px;
		int w = pic->w;
		for (int level = 0; pic->levels && level < 2 && many > 1.5f; level++) {
			src += w * pic->h;
			w /= 2;
			at /= 2;
			many /= 2;
		}
		int i = LV_CLAMP(0, (int)at, w - 1);
		cover_column(x, src + i * pic->h, pic->h, cy - hh * size, cy + hh * size,
					 share >= 1 ? 32 : (unsigned)(share * 32), mirror);
	}
}

// `opa` of 256. Within `fade` pixels of the two ends of what may be drawn on, the
// text comes out of the ground.
static void draw_mask(const mask_t *m, int x, int y, uint16_t ink, int opa, int clip1, int clip2, int fade) {
	if (!m->a || opa <= 0) {
		return;
	}
	for (int i = LV_MAX(0, clip1 - x); i < m->w && x + i <= clip2; i++) {
		int sx = x + i, edge = LV_MIN(sx - clip1, clip2 - sx), all = opa, dy;
		if (sx < 0 || sx >= VIEW_W) {
			continue;
		}
		if (edge < fade) {
			all = all * (edge + 1) / (fade + 1);
		}
		uint16_t *col = column(sx, &dy);
		const uint8_t *a = m->a + i * m->h;
		for (int j = LV_MAX(0, -y); j < m->h && y + j < VIEW_H; j++) {
			if (a[j]) {
				uint16_t *p = col + (y + j) * dy;
				*p = mix(*p, ink, (unsigned)(a[j] * all + 1024) >> 11);
			}
		}
	}
}

// ---------------------------------------------------------------------------
// Texts: written by LVGL on a page that is never shown, and kept as masks
// ---------------------------------------------------------------------------

static void mask_drop(mask_t *m) {
	free(m->a);
	memset(m, 0, sizeof(*m));
}

static mask_t mask_make(const char *text, const lv_font_t *font, int most) {
	mask_t m = {0};
	if (!text || !text[0]) {
		return m;
	}
	lv_point_t size;
	lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	int w = LV_MIN(size.x, most), h = lv_font_get_line_height(font);
	if (w <= 0) {
		return m;
	}
	lv_obj_set_style_text_font(plate_label, font, 0);
	lv_label_set_text(plate_label, text);
	lv_obj_set_size(plate_label, w, h);
	lv_obj_set_size(plate, w, h);
	lv_obj_update_layout(plate);
	lv_draw_buf_t *shot = lv_snapshot_take(plate, LV_COLOR_FORMAT_RGB565);
	if (!shot) {
		return m;
	}
	m.a = malloc((size_t)w * (size_t)h);
	if (m.a) {
		m.w = w;
		m.h = h;
		for (int y = 0; y < h; y++) {
			const uint16_t *row = (const uint16_t *)(const void *)(shot->data + (size_t)y * shot->header.stride);
			for (int x = 0; x < w; x++) {
				m.a[x * h + y] = (uint8_t)((63 - (row[x] >> 5 & 63)) * 255 / 63);
			}
		}
	}
	lv_draw_buf_destroy(shot);
	return m;
}

// FreeType bends a letter to the pixels it is drawn on, and at this size the
// round of an S shows it. Drawn three times as large and brought down, it keeps
// its shape.
static mask_t letter_make(const char *text) {
	mask_t big = mask_make(text, &font_ipod_letter, 240), m = {0};
	m.a = big.a ? calloc((size_t)((big.w + 2) / 3), (size_t)(big.h / 3)) : NULL;
	if (m.a) {
		m.w = (big.w + 2) / 3;
		m.h = big.h / 3;
		for (int x = 0; x < m.w; x++) {
			for (int y = 0; y < m.h; y++) {
				int sum = 0;
				for (int i = 3 * x; i < LV_MIN(3 * x + 3, big.w); i++) {
					const uint8_t *a = big.a + i * big.h + 3 * y;
					sum += a[0] + a[1] + a[2];
				}
				m.a[x * m.h + y] = (uint8_t)(sum / 9);
			}
		}
	}
	mask_drop(&big);
	return m;
}

static int base_to_top(const lv_font_t *font, int base) {
	return base - (lv_font_get_line_height(font) - font->base_line);
}

// ---------------------------------------------------------------------------
// The title bar
// ---------------------------------------------------------------------------

#define BAR_H 20
static const uint8_t BAR_SHADE[BAR_H] = {255, 254, 250, 246, 242, 236, 231, 226, 220, 214,
										 208, 201, 194, 188, 183, 179, 177, 176, 150, 160};
#define PLAY_X 272
#define PLAY_Y 4
#define PLAY_W 12
#define PLAY_H 11

static void bar_draw_cb(lv_event_t *e) {
	for (int y = 0; y < BAR_H; y++) {
		ipodmarks_rect(e, 0, y, VIEW_W, 1, BAR_SHADE[y] * 0x010101u, LV_OPA_COVER);
	}
	if (!bar_shown.loaded) {
		return;
	}
	static const uint32_t BLUE[PLAY_H] = {0x3b7f97, 0x4a91a8, 0x58a5c4, 0x62b1d0, 0x55b2db, 0x51b6e4,
										  0x4ca8d6, 0x4399c4, 0x3b88b0, 0x3a7a9c, 0x3e6f8c};
	if (!bar_shown.playing) {
		for (int y = 0; y < PLAY_H; y++) {
			ipodmarks_rect(e, PLAY_X + 1, PLAY_Y + y, 3, 1, BLUE[y], LV_OPA_COVER);
			ipodmarks_rect(e, PLAY_X + 7, PLAY_Y + y, 3, 1, BLUE[y], LV_OPA_COVER);
		}
		return;
	}
	for (int y = 0; y < PLAY_H; y++) {
		int off = LV_ABS(2 * y + 1 - PLAY_H);
		int length = PLAY_W * 256 * (PLAY_H - off) / PLAY_H, whole = length / 256;
		ipodmarks_rect(e, PLAY_X, PLAY_Y + y, whole, 1, BLUE[y], LV_OPA_COVER);
		ipodmarks_rect(e, PLAY_X + whole, PLAY_Y + y, length % 256 ? 1 : 0, 1, 0x2f6c88, (lv_opa_t)(length % 256));
		ipodmarks_rect(e, PLAY_X, PLAY_Y + y, 1, 1, 0x3a7289, LV_OPA_COVER);
	}
}

// True when it looks different from before.
static bool bar_refresh(void) {
	static device_state_t state; // too large for the stack
	device_state_get(&state);
	ipodmarks_status_t now;
	ipodmarks_read(&now);
	now.loaded = state.live || state.current_file[0];
	now.playing = state.status == AUDIO_STATUS_PLAYING;

	int track = -1;
	for (int i = 0; !state.live && state.current_file[0] && i < track_count; i++) {
		if (tracks[i].path && strcmp(tracks[i].path, state.current_file) == 0) {
			track = i;
			break;
		}
	}
	if (track != playing_track) {
		playing_track = track;
		dirty_panel = true;
	}

	if (bar_known && memcmp(&now, &bar_shown, sizeof(now)) == 0) {
		return false;
	}
	bar_shown = now;
	ipodmarks_set(&marks, &now);
	lv_obj_set_hidden(marks.play, true); // the blue one is drawn with the bar
	lv_obj_set_pos(marks.wifi, 4, 3);
	lv_obj_set_pos(marks.bt, now.wifi_on ? 21 : 4, 3);
	lv_obj_invalidate(bar);
	lv_obj_update_layout(bar);
	lv_draw_buf_t *shot = lv_snapshot_take(bar, LV_COLOR_FORMAT_RGB565);
	if (!shot) {
		return false;
	}
	for (int y = 0; y < BAR_H; y++) {
		const uint16_t *row = (const uint16_t *)(const void *)(shot->data + (size_t)y * shot->header.stride);
		for (int x = 0; x < VIEW_W; x++) {
			bar_px[x * BAR_H + y] = row[x];
		}
	}
	lv_draw_buf_destroy(shot);
	bar_known = true;
	return true;
}

static void draw_bar(unsigned share) {
	for (int x = 0; x < VIEW_W; x++) {
		int dy;
		uint16_t *col = column(x, &dy);
		const uint16_t *src = bar_px + x * BAR_H;
		for (int y = 0; y < BAR_H; y++) {
			col[y * dy] = share >= 32 ? src[y] : mix(col[y * dy], src[y], share);
		}
	}
}

// ---------------------------------------------------------------------------
// The albums
// ---------------------------------------------------------------------------

static bool window_row_cb(const char *name, const char *path, const char *artist, void *user) {
	int *got = user;
	if (*got >= WINDOW) {
		return false;
	}
	album_t *row = &window_rows[(*got)++];
	snprintf(row->name, sizeof(row->name), "%s", name ? name : "");
	snprintf(row->path, sizeof(row->path), "%s", path ? path : "");
	snprintf(row->artist, sizeof(row->artist), "%s", artist ? artist : "");
	return true;
}

static const album_t *album_at(int index) {
	if (!albums || index < 0 || index >= album_count) {
		return NULL;
	}
	if (window_first < 0 || index < window_first || index >= window_first + window_count) {
		int first = LV_CLAMP(0, index - WINDOW / 2, LV_MAX(0, album_count - WINDOW)), got = 0;
		library_index_window(albums, first, WINDOW, window_row_cb, &got);
		window_first = got ? first : -1;
		window_count = got;
		if (index >= first + got) {
			return NULL;
		}
	}
	return &window_rows[index - window_first];
}

static void face_levels(uint16_t *px) {
	uint16_t *to = px + COVER * COVER;
	for (int w = COVER; w > COVER / 4; w /= 2) {
		const uint16_t *from = to - w * COVER;
		for (int c = 0; c < w / 2; c++) {
			for (int y = 0; y < COVER; y++) {
				*to++ = half_of(from[2 * c * COVER + y], from[(2 * c + 1) * COVER + y]);
			}
		}
	}
}
#define FACE_PX (COVER * COVER + COVER * COVER / 2 + COVER * COVER / 4)

static void face_store(face_t *f, const cover_image_t *cover) {
	int w = (int)cover->dsc.header.w, h = (int)cover->dsc.header.h, side = LV_MIN(w, h);
	if (!cover->pixels || side <= 0) {
		return;
	}
	for (int y = 0; y < COVER; y++) {
		int sy = (h - side) / 2 + (2 * y + 1) * side / (2 * COVER);
		const uint16_t *row = (const uint16_t *)(const void *)(cover->pixels + (size_t)sy * cover->dsc.header.stride);
		for (int x = 0; x < COVER; x++) {
			f->px[x * COVER + y] = row[(w - side) / 2 + (2 * x + 1) * side / (2 * COVER)];
		}
	}
	face_levels(f->px);
	f->has = true;
}

// What stands in the row for an album without a picture, and for one whose
// picture is still on its way.
static void blank_make(void) {
	for (int x = 0; x < COVER; x++) {
		for (int y = 0; y < COVER; y++) {
			blank_px[x * COVER + y] = rgb_between(0xf0f0f1, 0xcfd0d3, y, COVER);
		}
	}
	const lv_image_dsc_t *glyph = &icon_album_big; // ARGB8888, as every icon
	int w = (int)glyph->header.w, h = (int)glyph->header.h;
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			int px = (COVER - w) / 2 + x, py = (COVER - h) / 2 + y;
			if (px >= 0 && px < COVER && py >= 0 && py < COVER) {
				unsigned a = glyph->data[(size_t)y * glyph->header.stride + (size_t)x * 4 + 3];
				uint16_t *p = &blank_px[px * COVER + py];
				*p = mix(*p, rgb(0xa3a5aa), a >> 3);
			}
		}
	}
	face_levels(blank_px);
}

static void face_free_up(int i) {
	if (faces[i].asked) {
		coverloader_release(COVERLOADER_COVERFLOW_BASE + i);
	}
	faces[i].index = -1;
	faces[i].asked = faces[i].settled = faces[i].has = false;
}

static int face_of(int index) {
	for (int i = 0; i < FACES; i++) {
		if (faces[i].index == index) {
			return i;
		}
	}
	return -1;
}

// The places around the middle, nearest first: 0, 1, -1, 2, ...
static int around(int middle, int n) { return middle + (n % 2 ? (n + 1) / 2 : -n / 2); }

static void faces_collect(void) {
	int middle = (int)lroundf(pos);
	for (int i = 0; i < FACES; i++) {
		cover_image_t got;
		bool finished = false;
		if (!faces[i].asked) {
			continue;
		}
		if (coverloader_take(COVERLOADER_COVERFLOW_BASE + i, &got, &finished)) {
			face_store(&faces[i], &got);
			cover_free(&got);
			dirty_all |= LV_ABS(faces[i].index - middle) <= SIDES;
			finished = true;
		}
		if (finished) {
			faces[i].asked = false;
			faces[i].settled = true;
		}
	}
}

// Gives the albums around the middle a place each and has their pictures read, a
// few at a time so that what comes into sight is never far down the line. With a
// `budget` those already in the cache are read here and now.
static bool faces_ask(uint32_t budget) {
	int middle = (int)lroundf(pos), asked = 0;
	uint32_t began = lv_tick_get();
	for (int i = 0; i < FACES; i++) {
		if (faces[i].index >= 0 && LV_ABS(faces[i].index - middle) > FACES / 2) {
			face_free_up(i);
		}
		asked += faces[i].asked;
	}
	for (int n = 0; n < FACES - 1 && asked < ASKED_MAX; n++) {
		int index = around(middle, n);
		if (index < 0 || index >= album_count) {
			continue;
		}
		int i = face_of(index);
		if (i < 0) {
			i = face_of(-1);
			for (int j = 0; i < 0 && j < FACES; j++) {
				if (LV_ABS(faces[j].index - middle) >= FACES / 2) {
					face_free_up(j);
					i = j;
				}
			}
			if (i < 0) {
				break;
			}
			faces[i].index = index;
		}
		if (faces[i].settled || faces[i].asked) {
			continue;
		}
		const album_t *album = album_at(index);
		if (!album || !album->path[0]) {
			faces[i].settled = true;
			continue;
		}
		cover_image_t kept;
		if (budget && lv_tick_elaps(began) < budget && cover_thumb_cached(album->path, COVER, &kept)) {
			face_store(&faces[i], &kept);
			cover_free(&kept);
			faces[i].settled = true;
			continue;
		}
		coverloader_request(COVERLOADER_COVERFLOW_BASE + i, album->path, COVER);
		faces[i].asked = true;
		asked++;
	}
	return asked > 0;
}

static picture_t picture_of(int index) {
	int i = face_of(index);
	return (picture_t){i >= 0 && faces[i].has ? faces[i].px : blank_px, COVER, COVER, true};
}

static void draw_album(int index, float place) {
	picture_t pic = picture_of(index);
	float away = fabsf(place), turn = LV_MIN(away, 1.0f), side = place < 0 ? -1.0f : 1.0f;
	float angle = turn * LEAN_DEG * (float)M_PI / 180.0f;
	float x = COVER_MID_X + side * (turn * FIRST_APART + LV_MAX(away - 1.0f, 0.0f) * NEXT_APART);
	draw_turned(&pic, x, COVER_MID_Y, COVER / 2, COVER / 2, cosf(angle), -side * sinf(angle), turn * LEAN_BACK, EYE,
				true);
}

// All but the one that is `left_out`, the furthest first.
static void draw_row(int left_out) {
	int lo = LV_MAX((int)floorf(pos) - SIDES + 1, 0), hi = LV_MIN((int)floorf(pos) + SIDES, album_count - 1);
	while (lo <= hi) {
		int index = pos - (float)lo > (float)hi - pos ? lo++ : hi--;
		if (index != left_out) {
			draw_album(index, (float)index - pos);
		}
	}
}

// ---------------------------------------------------------------------------
// The name under the middle cover, and the letter over a fast run
// ---------------------------------------------------------------------------

static void caption_drop(caption_t *c) {
	mask_drop(&c->title);
	mask_drop(&c->artist);
	c->index = -1;
}

static void caption_make(int index) {
	const album_t *album = album_at(index);
	caption_drop(&caption_was);
	caption_was = caption;
	memset(&caption, 0, sizeof(caption));
	caption.index = index;
	caption_at = caption_rest_at = lv_tick_get();
	if (!album) {
		return;
	}
	char title[256];
	library_album_title(album->name, title, sizeof(title));
	caption.title = mask_make(title, &font_ipod_title, 1600);
	caption.artist = mask_make(album->artist, &font_ipod_name, VIEW_W - 2 * CAPTION_EDGE);

	char letter = library_index_letter(album->artist);
	if (letter < 'A' || letter > 'Z') {
		letter = '#';
	}
	if (letter != letter_shown) {
		char text[2] = {letter, '\0'};
		mask_drop(&letter_mask);
		letter_mask = letter_make(text);
		letter_shown = letter;
	}
}

static int marquee_length(int width, int room) { return width > room ? width - room : 0; }

// How far a text longer than its room has run: it waits, runs to its end, waits
// there and starts again.
static int marquee(uint32_t since, int over) {
	if (!over) {
		return 0;
	}
	uint32_t run = (uint32_t)(over * 1000 / MARQUEE_PX_S), all = run + 2 * MARQUEE_WAIT_MS;
	uint32_t t = lv_tick_elaps(since) % all;
	return t < MARQUEE_WAIT_MS ? 0 : t < MARQUEE_WAIT_MS + run ? (int)((t - MARQUEE_WAIT_MS) * MARQUEE_PX_S / 1000) : over;
}

static void draw_title(const caption_t *c, int opa, bool runs) {
	int room = VIEW_W - 2 * CAPTION_EDGE, over = marquee_length(c->title.w, room);
	int x = over ? CAPTION_EDGE - (runs ? marquee(caption_rest_at, over) : 0) : (VIEW_W - c->title.w) / 2;
	draw_mask(&c->title, x, base_to_top(&font_ipod_title, TITLE_BASE), 0x0000, opa, over ? 2 : 0,
			  over ? VIEW_W - 3 : VIEW_W - 1, over ? CAPTION_EDGE - 2 : 0);
}

static void draw_caption(int opa) {
	int in = LV_MIN((int)(lv_tick_elaps(caption_at) * 256 / CAPTION_MS), 256);
	draw_title(&caption_was, opa * (256 - in) / 256, false);
	draw_mask(&caption_was.artist, (VIEW_W - caption_was.artist.w) / 2, base_to_top(&font_ipod_name, ARTIST_BASE), 0x0000,
			  opa * (256 - in) / 256, 0, VIEW_W - 1, 0);
	draw_title(&caption, opa * in / 256, true);
	draw_mask(&caption.artist, (VIEW_W - caption.artist.w) / 2, base_to_top(&font_ipod_name, ARTIST_BASE), 0x0000,
			  opa * in / 256, 0, VIEW_W - 1, 0);
}

// The strip under the title, kept so that a title on the move needs no more.
static void band(bool keep) {
	for (int x = 0; x < VIEW_W; x++) {
		int dy;
		uint16_t *col = column(x, &dy), *to = under_px + x * BAND_H;
		for (int y = 0; y < BAND_H; y++) {
			if (keep) {
				to[y] = col[(BAND_Y + y) * dy];
			} else {
				col[(BAND_Y + y) * dy] = to[y];
			}
		}
	}
}

#define LETTER_BOX 64
#define LETTER_ROUND 10
static void draw_letter(void) {
	int32_t left = (int32_t)(letter_until - lv_tick_get());
	if (left <= 0 || mode != MODE_COVERS) {
		return;
	}
	int opa = LV_MIN(left * 256 / 200, 256), x0 = COVER_MID_X - LETTER_BOX / 2, y0 = COVER_MID_Y - LETTER_BOX / 2;
	for (int x = 0; x < LETTER_BOX; x++) {
		int dy, in = LV_MIN(x, LETTER_BOX - 1 - x), cut = 0;
		if (in < LETTER_ROUND) {
			float r = LETTER_ROUND - 0.5f, d = r - (float)in;
			cut = (int)lroundf(LETTER_ROUND - sqrtf(LETTER_ROUND * LETTER_ROUND - d * d));
		}
		uint16_t *col = column(x0 + x, &dy);
		for (int y = cut; y < LETTER_BOX - cut; y++) {
			uint16_t *p = col + (y0 + y) * dy;
			*p = mix(*p, rgb(0x101216), (unsigned)(opa * 20 / 256));
		}
	}
	draw_mask(&letter_mask, COVER_MID_X - letter_mask.w / 2, COVER_MID_Y - letter_mask.h / 2, 0xffff, opa, 0, VIEW_W - 1, 0);
}

// ---------------------------------------------------------------------------
// The back: the songs
// ---------------------------------------------------------------------------

static void lengths_let_go(lengths_t *l) {
	if (!l || atomic_fetch_sub(&l->refs, 1) != 1) {
		return;
	}
	for (int i = 0; i < l->count; i++) {
		free(l->paths[i]);
	}
	free(l->paths);
	free(l->seconds);
	free(l);
}

static int length_of(const char *path) {
	decode_format_t format = decode_detect_format(path);
	decoder_t *dec = format == DECODE_FORMAT_UNKNOWN ? NULL : decoder_open(path, format);
	if (!dec) {
		return -1;
	}
	uint64_t count = decoder_total_pcm_frames(dec);
	int rate = decoder_sample_rate(dec);
	decoder_close(dec);
	return count && rate > 0 ? (int)((count + (uint64_t)rate / 2) / (uint64_t)rate) : -1;
}

static void *lengths_main(void *arg) {
	lengths_t *l = arg;
	thread_be_low_priority("songlengths");
	for (int i = 0; i < l->count && !atomic_load(&l->stop); i++) {
		l->seconds[i] = l->paths[i] ? length_of(l->paths[i]) : -1;
		atomic_store(&l->done, i + 1); // what stands before it may be read
	}
	lengths_let_go(l);
	return NULL;
}

static void lengths_start(void) {
	lengths_t *l = calloc(1, sizeof(*l));
	if (!l) {
		return;
	}
	l->paths = calloc((size_t)track_count, sizeof(*l->paths));
	l->seconds = calloc((size_t)track_count, sizeof(*l->seconds));
	l->count = l->paths && l->seconds ? track_count : 0;
	for (int i = 0; i < l->count; i++) {
		l->paths[i] = tracks[i].path ? strdup(tracks[i].path) : NULL;
	}
	atomic_init(&l->refs, 2);
	pthread_t thread;
	if (pthread_create(&thread, NULL, lengths_main, l) != 0) {
		atomic_store(&l->refs, 1);
		lengths_let_go(l);
		return;
	}
	pthread_detach(thread);
	lengths = l;
}

static bool lengths_wait(void) { return lengths && atomic_load(&lengths->done) < lengths->count; }

static void back_drop(void) {
	for (int i = 0; i < track_count; i++) {
		free(tracks[i].name);
		free(tracks[i].path);
	}
	free(tracks);
	tracks = NULL;
	track_count = 0;
	playing_track = -1;
	library_index_close(back_ix);
	back_ix = NULL;
	if (lengths) {
		atomic_store(&lengths->stop, true);
		lengths_let_go(lengths);
		lengths = NULL;
	}
	lengths_seen = 0;
	mask_drop(&head_title);
	mask_drop(&head_artist);
	for (size_t i = 0; i < sizeof(rowtexts) / sizeof(rowtexts[0]); i++) {
		mask_drop(&rowtexts[i].name);
		mask_drop(&rowtexts[i].time);
		rowtexts[i].index = -1;
	}
}

static bool track_row_cb(const char *name, const char *path, const char *artist, void *user) {
	(void)artist;
	int *room = user;
	if (track_count >= *room) {
		return false;
	}
	tracks[track_count].name = strdup(name ? name : "");
	tracks[track_count].path = path && path[0] ? strdup(path) : NULL;
	track_count++;
	return true;
}

static bool back_fill(int index) {
	const album_t *album = album_at(index);
	back_drop();
	if (!album) {
		return false;
	}
	snprintf(back_album, sizeof(back_album), "%s", album->name);
	back_ix = library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_ALBUM, back_album, LIBRARY_ORDER_DEFAULT, false);
	int room = LV_MIN(library_index_count(back_ix), TRACKS_MAX);
	tracks = room > 0 ? calloc((size_t)room, sizeof(*tracks)) : NULL;
	if (!tracks) {
		back_drop();
		return false;
	}
	library_index_window(back_ix, 0, room, track_row_cb, &room);
	char title[256];
	library_album_title(back_album, title, sizeof(title));
	head_title = mask_make(title, &font_ipod_ask, PANEL_W - 2 * NAME_X);
	head_artist = mask_make(album->artist, &font_ipod_by, PANEL_W - 2 * NAME_X);
	chosen = top_row = 0;
	list_drag = 0;
	chosen_at = lv_tick_get();
	scrolled_at = 0;
	bar_refresh(); // finds the song that is playing among them
	return true;
}

static int seconds_of(int index) { return lengths && index < atomic_load(&lengths->done) ? lengths->seconds[index] : -1; }

static int name_room(const rowtext_t *t) { return TIME_RIGHT - NAME_X - (t->time.w ? t->time.w + NAME_GAP : 0); }

static rowtext_t *rowtext_of(int index, bool whole) {
	const int n = sizeof(rowtexts) / sizeof(rowtexts[0]);
	rowtext_t *t = NULL;
	int seconds = seconds_of(index);
	for (int i = 0; i < n && !t; i++) {
		t = rowtexts[i].index == index ? &rowtexts[i] : NULL;
	}
	if (t && t->seconds == seconds && t->whole == whole) {
		return t;
	}
	for (int i = 0; i < n && !t; i++) {
		t = rowtexts[i].index < top_row - 1 || rowtexts[i].index > top_row + ROWS_SEEN ? &rowtexts[i] : NULL;
	}
	if (!t) {
		t = &rowtexts[index % n];
	}
	mask_drop(&t->name);
	mask_drop(&t->time);
	t->index = index;
	t->seconds = seconds;
	t->whole = whole;
	char text[16] = "";
	if (seconds >= 3600) {
		snprintf(text, sizeof(text), "%d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
	} else if (seconds >= 0) {
		snprintf(text, sizeof(text), "%d:%02d", seconds / 60, seconds % 60);
	}
	t->time = mask_make(text, &font_ipod_sub, 80);
	t->name = mask_make(tracks[index].name, &font_ipod_sub, whole ? 1600 : name_room(t));
	return t;
}

// As draw_mask(), onto the back.
static void panel_mask(const mask_t *m, int x, int y, uint16_t ink, int opa, int clip1, int clip2, int top) {
	for (int i = LV_MAX(0, clip1 - x); m->a && i < m->w && x + i <= clip2; i++) {
		uint16_t *col = panel_px + (x + i) * PANEL_H;
		const uint8_t *a = m->a + i * m->h;
		for (int j = LV_MAX(0, top - y); j < m->h && y + j < PANEL_H; j++) {
			col[y + j] = mix(col[y + j], ink, (unsigned)(a[j] * opa + 1024) >> 11);
		}
	}
}

static void panel_band(int y1, int y2, const uint16_t *shades, int from, int top) {
	for (int x = 1; x < PANEL_W - 1; x++) {
		uint16_t *col = panel_px + x * PANEL_H;
		for (int y = LV_MAX(y1, top); y < LV_MIN(y2, PANEL_H); y++) {
			col[y] = shades[y - y1 + from];
		}
	}
}

static int list_pixels(void) { return LV_MAX(0, (track_count - ROWS_SEEN) * ROW_H); }

static void panel_row(int index, int y) {
	static uint16_t blue[ROW_H], plain[2][ROW_H];
	if (!blue[0]) {
		for (int i = 0; i < ROW_H; i++) {
			blue[i] = i == 0 ? rgb(0x2b7f9f) : i == ROW_H - 1 ? rgb(0x064f8e) : rgb_between(0x24a8d4, 0x0a62b8, i - 1, ROW_H - 3);
			plain[0][i] = rgb(0xe6e9f0);
			plain[1][i] = rgb(0xffffff);
		}
	}
	bool on = index == chosen && index < track_count;
	panel_band(y, y + ROW_H, on ? blue : plain[index % 2], 0, HEAD_H);
	if (index >= track_count) {
		return;
	}
	rowtext_t *t = rowtext_of(index, on);
	uint16_t ink = on ? 0xffff : 0x0000;
	int top = y + base_to_top(&font_ipod_sub, ROW_BASE), room = name_room(t);
	int x = NAME_X - (on ? marquee(chosen_at, marquee_length(t->name.w, room)) : 0);
	panel_mask(&t->name, x, top, ink, 256, NAME_X, NAME_X + room - 1, HEAD_H);
	panel_mask(&t->time, TIME_RIGHT - t->time.w, top, ink, 256, 0, PANEL_W - 2, HEAD_H);
	if (index == playing_track) {
		for (int i = 0; i < 5; i++) { // a small triangle before the name
			static const uint8_t HALF[5] = {3, 3, 2, 1, 0};
			for (int j = -HALF[i]; j <= HALF[i]; j++) {
				int py = y + 12 + j;
				if (py >= HEAD_H && py < PANEL_H) {
					panel_px[(4 + i) * PANEL_H + py] = ink;
				}
			}
		}
	}
}

static int scroll_px(void) { return top_row * ROW_H + (int)list_drag; }

static void paint_panel(void) {
	static uint16_t head[HEAD_H];
	if (!head[0]) {
		for (int i = 0; i < HEAD_H; i++) {
			head[i] = i == 0 ? rgb(0x3f5f78) : i >= HEAD_H - 2 ? rgb(0x4a6378) : rgb_between(0x3f7299, 0x6c9cbf, i - 1, HEAD_H - 4);
		}
	}
	int scroll = scroll_px(), first = LV_MAX(scroll / ROW_H, 0);
	for (int i = first, y = HEAD_H + first * ROW_H - scroll; y < PANEL_H; i++, y += ROW_H) {
		panel_row(i, y);
	}
	panel_band(0, HEAD_H, head, 0, 0);
	panel_mask(&head_title, NAME_X, base_to_top(&font_ipod_ask, 21), 0xffff, 256, 0, PANEL_W - 2, 0);
	panel_mask(&head_artist, NAME_X, base_to_top(&font_ipod_by, 37), rgb(0xd6e4ee), 256, 0, PANEL_W - 2, 0);
	for (int y = 0; y < PANEL_H; y++) { // its two edges
		panel_px[y] = panel_px[(PANEL_W - 1) * PANEL_H + y] = y < HEAD_H ? rgb(0x3f5f78) : rgb(0xa6a8b0);
	}
	uint32_t ago = lv_tick_elaps(scrolled_at);
	if (scrolled_at && ago < BAR_SHOWN_MS && list_pixels()) {
		int opa = LV_MIN((int)(BAR_SHOWN_MS - ago) * 32 / 250, 32), track = ROWS_SEEN * ROW_H - 8;
		int length = LV_MAX(track * ROWS_SEEN / track_count, 16);
		int y0 = HEAD_H + 4 + (track - length) * LV_CLAMP(0, scroll, list_pixels()) / list_pixels();
		for (int x = PANEL_W - 7; x < PANEL_W - 4; x++) {
			for (int y = y0; y < y0 + length; y++) {
				uint16_t *p = &panel_px[x * PANEL_H + y];
				*p = mix(*p, rgb(0x22202e), (unsigned)opa);
			}
		}
	}
}

static void lay_panel(void) { // flat, pixel for pixel
	for (int x = 0; x < PANEL_W; x++) {
		int dy;
		uint16_t *col = column(PANEL_X + x, &dy);
		const uint16_t *src = panel_px + x * PANEL_H;
		for (int y = PANEL_Y; y < VIEW_H; y++) {
			col[y * dy] = src[y - PANEL_Y];
		}
	}
}

// Its right edge comes forward and goes round to the left, and the whole grows.
static void draw_flip(float p) {
	float grown = p * sqrtf(p); // slower than it turns
	float angle = p * (float)M_PI, cy = COVER_MID_Y + (PANEL_Y + PANEL_H / 2 - COVER_MID_Y) * grown;
	if (p < 0.5f) {
		picture_t pic = picture_of(target);
		float half = COVER / 2 * (1 + grown);
		draw_turned(&pic, COVER_MID_X, cy, half, half, cosf(angle), -sinf(angle), 0, FLIP_EYE, true);
	} else if (p < 1) {
		picture_t pic = {panel_px, PANEL_W, PANEL_H, false};
		float size = (1 + grown) / 2;
		draw_turned(&pic, COVER_MID_X, cy, PANEL_W / 2 * size, PANEL_H / 2 * size, -cosf(angle), sinf(angle), 0, FLIP_EYE,
					false);
	} else {
		lay_panel();
	}
}

// ---------------------------------------------------------------------------
// Coming in: the screen before gives way, and out of Now Playing its picture
// turns into the middle of the row
// ---------------------------------------------------------------------------

#define ART_X ((VIEW_H - IPODVIEW_ART) / 2)
#define ART_Y IPODVIEW_BAR_H

static void mix_before(unsigned share) {
	int pitch = (int)(frame->header.stride / 2);
	uint16_t *to = (uint16_t *)(void *)frame->data;
	for (int y = 0; y < VIEW_W; y++) {
		for (int x = 0; x < VIEW_H; x++) {
			to[y * pitch + x] = mix(before[y * VIEW_H + x], to[y * pitch + x], share);
		}
	}
}

static inline uint16_t art_at(int a, int b) { return before[(ART_Y + b) * VIEW_H + ART_X + a]; }

// `left` goes from 1 to 0; the reflection comes in by `share` of 32.
static void draw_art(float left, unsigned share) {
	float angle = left * (float)M_PI / 2, c = cosf(angle), s = sinf(angle);
	float side = COVER + (IPODVIEW_ART - COVER) * left, per = IPODVIEW_ART / side;
	// Where the picture stood, seen lying down.
	float cx = COVER_MID_X + (ART_Y + IPODVIEW_ART / 2 - COVER_MID_X) * left;
	float cy = COVER_MID_Y + (VIEW_H - ART_X - IPODVIEW_ART / 2 - COVER_MID_Y) * left;
	int reach = (int)(side * 0.71f) + 2, deep = reach + MIRROR_H;
	int32_t da = (int32_t)(-s * per * ONE), db = (int32_t)(c * per * ONE);
	const int32_t end = IPODVIEW_ART * ONE, mirror = (int32_t)(MIRROR_H * per * ONE);
	for (int x = LV_MAX((int)cx - deep, 0); x < LV_MIN((int)cx + deep, VIEW_W); x++) {
		int dy, y = LV_MAX((int)cy - reach, 0);
		uint16_t *col = column(x, &dy);
		float px = (float)x + 0.5f - cx, py = (float)y + 0.5f - cy;
		int32_t a = (int32_t)(((px * c - py * s) * per + IPODVIEW_ART / 2) * ONE);
		int32_t b = (int32_t)(((px * s + py * c) * per + IPODVIEW_ART / 2) * ONE);
		for (; y < LV_MIN((int)cy + deep, VIEW_H); y++, a += da, b += db) {
			if (a < 0 || a >= end || b < 0 || b >= end + mirror) {
				continue;
			}
			int i = a >> 16, j = b >> 16, i2 = LV_MIN(i + 1, IPODVIEW_ART - 1);
			if (b < end) {
				int j2 = LV_MIN(j + 1, IPODVIEW_ART - 1);
				col[y * dy] = half_of(half_of(art_at(i, j), art_at(i2, j)), half_of(art_at(i, j2), art_at(i2, j2)));
			} else {
				j = LV_MAX(2 * IPODVIEW_ART - 1 - j, 0);
				uint16_t c16 = pale(half_of(art_at(i, j), art_at(i2, j)), mirror_share((int)((float)((b - end) >> 16) / per)));
				col[y * dy] = mix(col[y * dy], c16, share);
			}
		}
	}
}

static float ease(uint32_t t, uint32_t all) { // what is left of the way
	float left = 1 - LV_MIN((float)t / (float)all, 1.0f);
	return left * left * left;
}

// ---------------------------------------------------------------------------
// A frame
// ---------------------------------------------------------------------------

static void compose(void) {
	uint32_t t = enter == ENTER_NONE ? 0 : lv_tick_elaps(enter_at);
	memset(frame->data, 0xff, (size_t)frame->header.stride * VIEW_W);
	float p = flipping ? flip : mode == MODE_LIST ? 1.0f : 0.0f;
	bool art = enter == ENTER_PLAYER;

	draw_row(p > 0 || art ? target : -1);
	if (p > 0) {
		draw_flip(p);
	}
	if (enter != ENTER_NONE && t < ENTER_MIX_MS) {
		if (!art) {
			draw_bar(32);
			draw_caption(256);
		}
		mix_before(t * 32 / ENTER_MIX_MS);
	} else if (enter == ENTER_PAGE) {
		enter = ENTER_NONE;
	}
	if (art) {
		draw_art(ease(t, ENTER_MS), LV_MIN(t * 32 / ENTER_MIX_MS, 32));
		draw_bar((unsigned)LV_CLAMP(0, ((int)t - 400) * 32 / 200, 32));
		if (t >= ENTER_MS) {
			enter = ENTER_NONE;
			caption_at = lv_tick_get(); // its name comes last
			caption_drop(&caption_was);
			dirty_all = true;
		}
	} else if (enter == ENTER_NONE) {
		draw_bar(32);
		if (p < 0.2f) {
			band(true);
			draw_caption((int)(256 * (1 - 5 * p)));
		}
		draw_letter();
	}
	lv_obj_invalidate(image);
}

static void rest(void) {
	dirty_all = true;
	beat_soon();
}

static void flip_to(mode_t_ to) {
	mode = to;
	flipping = true;
	flip_ms = 0;
	flip_new = true;
	rest();
}

static void turn_over(void) {
	open_back = false;
	pos = (float)target;
	if (!back_fill(target)) {
		return;
	}
	paint_panel();
	flip_to(MODE_LIST);
}

static uint32_t work(void) {
	uint32_t now = lv_tick_get(), dt = LV_MIN(now - beat_at, 60);
	static uint32_t status_at;
	beat_at = now;
	if (library_index_stale(albums)) { // a scan has gone over the library
		finish_close();
		return IDLE_MS;
	}
	if (now - status_at >= IDLE_MS || !bar_known) {
		status_at = now;
		if (bar_refresh()) {
			dirty_all = true;
		}
	}

	bool moving = enter != ENTER_NONE;
	dirty_all |= moving;
	float way = (float)target - pos;
	if (way != 0) {
		pos = fabsf(way) < 0.004f ? (float)target : pos + way * (1 - expf(-(float)dt / STEP_TAU));
		dirty_all = moving = true;
	} else if (open_back) {
		turn_over(); // reads the album, which takes its time
		now = lv_tick_get();
	}
	int nearest = (int)lroundf(pos);
	if (nearest != caption.index && now - caption_at >= 60) {
		caption_make(nearest);
		now = lv_tick_get();
		dirty_all = true;
	}
	if (now - caption_at < CAPTION_MS + FRAME_MS * 2 || nearest != caption.index) {
		dirty_all = moving = true;
	}
	if ((int32_t)(letter_until - now) > -2 * FRAME_MS) {
		dirty_all = moving = true;
	}
	if (flipping) {
		flip_ms += flip_new ? 0 : dt;
		flip_new = false;
		float left = ease(flip_ms, FLIP_MS);
		flip = mode == MODE_LIST ? 1 - left : left;
		if (flip_ms >= FLIP_MS) {
			flipping = false;
			if (mode == MODE_LIST) {
				lengths_start(); // opens every file, which would take the time from the turning
			}
			if (mode == MODE_COVERS) {
				back_drop();
				caption_rest_at = now;
			}
		}
		dirty_all = moving = true;
	}

	faces_collect();
	bool waiting = faces_ask(0);

	// The list's own small things: lengths coming in, the bar going out, the
	// chosen name running through.
	bool runs = false;
	if (mode == MODE_LIST) {
		int done = lengths ? atomic_load(&lengths->done) : 0;
		if (done != lengths_seen) {
			lengths_seen = done;
			dirty_panel = true;
		}
		waiting |= lengths_wait();
		if (scrolled_at && now - scrolled_at < BAR_SHOWN_MS + 2 * MARQUEE_MS) {
			runs = true;
		}
		rowtext_t *t = chosen < track_count ? rowtext_of(chosen, true) : NULL;
		runs |= t && marquee_length(t->name.w, name_room(t)) > 0;
		dirty_panel |= runs;
	} else if (!moving && marquee_length(caption.title.w, VIEW_W - 2 * CAPTION_EDGE) > 0) {
		runs = dirty_band = true;
	}

	if (mode == MODE_LIST && dirty_panel) {
		paint_panel();
		if (!dirty_all) {
			lay_panel();
			touched_area(PANEL_X, PANEL_Y, PANEL_X + PANEL_W - 1, VIEW_H - 1);
		}
	}
	if (dirty_all) {
		dirty_all = false;
		compose();
		moving |= dirty_all;
	} else if (dirty_band && mode == MODE_COVERS) {
		band(false);
		draw_title(&caption, 256, true);
		touched_area(0, BAND_Y, VIEW_W - 1, BAND_Y + BAND_H - 1);
	}
	dirty_panel = dirty_band = false;
	return moving ? FRAME_MS : runs ? MARQUEE_MS : waiting ? WAIT_MS : IDLE_MS;
}

static void beat_cb(lv_timer_t *timer) {
	if (!is_open || leaving || !frame) {
		lv_timer_pause(timer);
		return;
	}
	uint32_t next = work();
	if (is_open) {
		lv_timer_set_period(timer, next);
	}
}

static void beat_soon(void) {
	if (!is_open || leaving) {
		return;
	}
	if (lv_timer_get_paused(beat) || lv_tick_elaps(beat_at) > 60) {
		beat_at = lv_tick_get(); // it was at rest: no time has passed for what starts now
	}
	lv_timer_set_period(beat, FRAME_MS);
	lv_timer_resume(beat);
	lv_timer_ready(beat);
}

// ---------------------------------------------------------------------------
// Keys and fingers
// ---------------------------------------------------------------------------

static void choose(int index) {
	index = LV_CLAMP(0, index, track_count - 1);
	if (index != chosen) {
		chosen = index;
		chosen_at = lv_tick_get();
	}
	list_drag = 0;
	top_row = LV_CLAMP(chosen - ROWS_SEEN + 1, top_row, chosen);
	top_row = LV_CLAMP(0, top_row, LV_MAX(0, track_count - ROWS_SEEN));
	scrolled_at = lv_tick_get();
	dirty_panel = true;
	beat_soon();
}

static void go_to(int index) {
	target = LV_CLAMP(0, index, album_count - 1);
	beat_soon();
}

void coverflow_turn(bool down) {
	if (!is_open || leaving || enter != ENTER_NONE) {
		return;
	}
	int way = down ? 1 : -1;
	streak = lv_tick_elaps(streak_at) < STREAK_GAP_MS && streak * way > 0 ? streak + way : way;
	streak_at = lv_tick_get();
	int held = LV_ABS(streak);
	if (mode == MODE_LIST) {
		choose(chosen + way);
		return;
	}
	if (flipping) {
		return;
	}
	open_back = false;
	// One at a time at first, then faster and faster, as far as there is something
	// to pass: through the largest library in a few seconds.
	int most = LV_CLAMP(2, album_count / 50, 12);
	go_to(target + way * (held < 5 ? 1 : LV_MIN(1 + (held - 3) / 4, most)));
	if (held >= LETTER_STREAK) {
		letter_until = lv_tick_get() + LETTER_MS;
	}
}

static void play_track(int index) {
	if (index == playing_track) {
		player_key_play_pause();
	} else if (back_ix && device_state_play_index(library_index_clone(back_ix), index)) {
		playlist_set_album(back_album); // what "play consecutive albums" goes on from
		device_state_refresh_normalization();
		player_refresh_now_playing();
	}
	bar_known = false; // looked at again at once
	dirty_panel = true;
	beat_soon();
}

void coverflow_select(void) {
	if (!is_open || leaving || enter != ENTER_NONE) {
		return;
	}
	if (mode == MODE_LIST) {
		if (!flipping) {
			play_track(chosen);
		}
	} else if (!flipping) {
		open_back = true; // as soon as it stands in the middle
		beat_soon();
	}
}

void coverflow_back(void) {
	if (!is_open || leaving) {
		return;
	}
	if (mode == MODE_LIST) {
		if (!flipping) {
			flip_to(MODE_COVERS);
		}
	} else {
		coverflow_close(true);
	}
}

static void finger(lv_point_t *p) {
	lv_indev_get_point(lv_indev_active(), p);
	*p = turned ? (lv_point_t){VIEW_W - 1 - p->y, p->x} : (lv_point_t){p->y, VIEW_H - 1 - p->x};
}

static void tapped(lv_point_t p) {
	if (mode == MODE_LIST) {
		if (p.x < PANEL_X || p.x >= PANEL_X + PANEL_W || p.y < PANEL_Y + HEAD_H) {
			coverflow_back();
			return;
		}
		int index = (p.y - PANEL_Y - HEAD_H + scroll_px()) / ROW_H;
		if (index < track_count && !flipping) {
			chosen = index;
			chosen_at = lv_tick_get();
			play_track(index);
		}
		return;
	}
	int off = LV_ABS(p.x - COVER_MID_X);
	if (p.y <= BAR_H) {
		coverflow_back();
	} else if (off <= COVER / 2) {
		coverflow_select();
	} else {
		go_to(target + (p.x < COVER_MID_X ? -1 : 1) * (1 + (int)((float)(off - COVER / 2) / (NEXT_APART + 4))));
	}
}

#define DRAG_PX 8
#define ALBUM_PX 56.0f // a finger's way from one album to the next
#define LEAVE_PX 60

static void touch_cb(lv_event_t *e) {
	static lv_point_t from, last;
	static float pos_from, drag_from, speed;
	static uint32_t last_at;
	static enum { TAP, ALONG, ACROSS, DONE } way;
	lv_event_code_t code = lv_event_get_code(e);
	if (!lv_indev_active() || !is_open || leaving || enter != ENTER_NONE) {
		way = DONE;
		return;
	}
	lv_point_t p;
	finger(&p);
	if (code == LV_EVENT_PRESSED) {
		from = last = p;
		last_at = lv_tick_get();
		speed = 0;
		pos_from = pos;
		drag_from = (float)scroll_px();
		way = TAP;
		return;
	}
	if (way == DONE) {
		return;
	}
	int dx = p.x - from.x, dy = p.y - from.y;
	if (code == LV_EVENT_PRESSING) {
		if (way == TAP && LV_MAX(LV_ABS(dx), LV_ABS(dy)) > DRAG_PX) {
			way = LV_ABS(dx) >= LV_ABS(dy) ? ALONG : ACROSS;
		}
		uint32_t dt = lv_tick_elaps(last_at);
		float moved = way == ALONG ? (float)(p.x - last.x) : (float)(p.y - last.y);
		if (dt > 0 && way != TAP) {
			speed = 0.6f * speed + 0.4f * moved / (float)dt;
			last = p;
			last_at = lv_tick_get();
		}
		if (way == ALONG && mode == MODE_COVERS && !flipping) {
			open_back = false;
			pos = LV_CLAMP(0.0f, pos_from - (float)dx / ALBUM_PX, (float)(album_count - 1));
			target = (int)lroundf(pos);
			// It stays under the finger: what the beat would add is a pixel or two.
			rest();
		} else if (way == ACROSS && mode == MODE_LIST && !flipping) {
			float scroll = LV_CLAMP(0.0f, drag_from - (float)dy, (float)list_pixels());
			top_row = (int)scroll / ROW_H;
			list_drag = scroll - (float)(top_row * ROW_H);
			scrolled_at = lv_tick_get();
			dirty_panel = true;
			beat_soon();
		} else if (way == ACROSS && mode == MODE_COVERS && LV_ABS(dy) > LEAVE_PX) {
			way = DONE;
			coverflow_back();
		}
		return;
	}
	// Let go.
	if (way == TAP && code == LV_EVENT_RELEASED) {
		tapped(p);
	} else if (way == ALONG && mode == MODE_COVERS && !flipping) {
		go_to((int)lroundf(pos - speed * 260.0f / ALBUM_PX));
	} else if (way == ACROSS && mode == MODE_LIST) {
		top_row = LV_CLAMP(0, (int)lroundf((float)scroll_px() / ROW_H), LV_MAX(0, track_count - ROWS_SEEN));
		list_drag = 0;
		dirty_panel = true;
		beat_soon();
	}
	way = DONE;
}

// ---------------------------------------------------------------------------
// Coming and going
// ---------------------------------------------------------------------------

#define UNDER_PX (VIEW_W * BAND_H)
#define PANEL_PX (PANEL_W * PANEL_H)
#define ALL_PX (UNDER_PX + PANEL_PX + FACE_PX * (FACES + 1) + VIEW_W * BAR_H)

static void buffers_free(void) {
	if (frame) {
		lv_image_set_src(image, NULL);
		lv_image_cache_drop(frame);
		lv_draw_buf_destroy(frame);
		frame = NULL;
	}
	big_free(under_px, ALL_PX * sizeof(uint16_t));
	big_free(window_rows, WINDOW * sizeof(*window_rows));
	under_px = NULL;
	window_rows = NULL;
}

static bool buffers_alloc(void) {
	frame = lv_draw_buf_create(VIEW_H, VIEW_W, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
	under_px = big_alloc(ALL_PX * sizeof(uint16_t));
	window_rows = big_alloc(WINDOW * sizeof(*window_rows));
	if (!frame || !under_px || !window_rows) {
		buffers_free();
		return false;
	}
	panel_px = under_px + UNDER_PX;
	bar_px = panel_px + PANEL_PX;
	blank_px = bar_px + VIEW_W * BAR_H;
	face_px = blank_px + FACE_PX;
	for (int i = 0; i < FACES; i++) {
		faces[i] = (face_t){.index = -1, .px = face_px + i * FACE_PX};
	}
	window_first = -1;
	window_count = 0;
	bar_known = false;
	blank_make();
	lv_image_set_src(image, frame);
	return true;
}

// The album that is playing, or the first of the first artist.
static int first_album(bool *is_playing) {
	static device_state_t state;
	char value[256];
	*is_playing = false;
	device_state_get(&state);
	if (!state.live && state.current_file[0] && library_track_album_value(state.current_file, value, sizeof(value))) {
		int at = library_index_find_name(albums, value);
		if (at >= 0) {
			*is_playing = true;
			return at;
		}
	}
	return 0;
}

static void finish_close(void) {
	if (!is_open) {
		return;
	}
	lv_anim_delete(image, NULL);
	lv_timer_pause(beat);
	is_open = leaving = false;
	lv_obj_set_hidden(root, true);
	back_drop();
	for (int i = 0; i < FACES; i++) {
		face_free_up(i);
	}
	caption_drop(&caption);
	caption_drop(&caption_was);
	mask_drop(&letter_mask);
	letter_shown = 0;
	before = NULL;
	buffers_free();
	if (power_screen_is_on() && !screensaver_is_visible()) {
		videoplayer_ui_resume();
	}
}

static void leave_cb(void *obj, int32_t v) { lv_obj_set_style_image_opa(obj, (lv_opa_t)v, 0); }
static void left_cb(lv_anim_t *a) {
	(void)a;
	finish_close();
}

void coverflow_close(bool animate) {
	if (!is_open) {
		return;
	}
	if (!animate) {
		finish_close();
		return;
	}
	if (leaving) {
		return;
	}
	leaving = true;
	lv_timer_pause(beat);
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, image);
	lv_anim_set_exec_cb(&a, leave_cb);
	lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
	lv_anim_set_duration(&a, LEAVE_MS);
	lv_anim_set_completed_cb(&a, left_cb);
	lv_anim_start(&a);
}

bool coverflow_is_open(void) { return is_open; }

static bool has_room(void) {
	return usable && !wifitransfer_get_enabled() && !usbdac_is_active() && !btreceiver_is_active() &&
		   !screenlock_is_up() && !timepage_ring_showing();
}

static bool show(bool from_dark) {
	if (is_open && !leaving) {
		return true;
	}
	finish_close();
	if (!has_room()) {
		return false;
	}
	if (!library_is_open()) {
		if (!from_dark) {
			gui_notify_no_card();
		}
		return false;
	}
	// Building the list asks the library about every album, so it is kept for the
	// next time.
	if (!albums || library_index_stale(albums)) {
		library_index_close(albums);
		albums = library_index_open(LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_ARTIST, false);
	}
	album_count = library_index_count(albums);
	if (album_count <= 0) {
		if (!from_dark) {
			gui_notify_popup("library_empty_note");
		}
		return false;
	}
	turned = display_get_rotated();
	if (!buffers_alloc()) {
		return false;
	}

	bool on_playing;
	target = first_album(&on_playing);
	pos = (float)target;
	mode = MODE_COVERS;
	flipping = open_back = false;
	flip = 0;
	streak = 0;
	letter_until = lv_tick_get() - 1000;
	caption.index = caption_was.index = -1;
	is_open = true;

	playermenu_close(false);
	before = NULL;
	enter = ENTER_NONE;
	int w = 0, h = 0;
	if (!from_dark && !turned) { // the other way round the picture would have to be turned as well
		before = display_capture_frame(&w, &h);
	}
	if (before && w == VIEW_H && h == VIEW_W) {
		enter = on_playing && player_sheet_is_open() && !screensaver_is_visible() ? ENTER_PLAYER : ENTER_PAGE;
	}
	faces_ask(120);
	bar_refresh();
	caption_make(target);
	caption_drop(&caption_was);
	caption_at -= CAPTION_MS;
	enter_at = beat_at = lv_tick_get();

	videoplayer_ui_suspend(); // a film is drawn over everything LVGL draws
	compose();
	lv_obj_set_style_image_opa(image, LV_OPA_COVER, 0);
	lv_obj_set_hidden(root, false);
	lv_obj_move_foreground(root);
	rest();
	return true;
}

bool coverflow_show(void) { return show(false); }

void coverflow_open(void) {
	if (coverflow_enabled()) {
		show(false);
	}
}

bool coverflow_double_press(bool from_dark) {
	if (is_open && !leaving && !from_dark) {
		coverflow_close(true);
		return true;
	}
	if (is_open && !leaving) {
		finish_close(); // starts afresh, on what is playing now
	}
	if (!show(from_dark)) {
		return false;
	}
	screensaver_hide(); // it is behind this already
	return true;
}

// ---------------------------------------------------------------------------
// The pull from the edge: a setting of its own, and off unless switched on
// ---------------------------------------------------------------------------

bool coverflow_enabled(void) { return usable && config_get_int("library", "coverflow", 0) != 0; }

void coverflow_set_enabled(bool on) {
	config_set_int("library", "coverflow", on ? 1 : 0);
	config_save();
}

static bool pulling, pull_committed;
static int pulled;

bool coverflow_drag_begin(void) {
	pulling = !is_open && coverflow_enabled() && has_room();
	pulled = 0;
	return pulling;
}

void coverflow_drag_update(int dy) { pulled = dy; }

void coverflow_drag_end(void) {
	if (pulling && LV_ABS(pulled) > VIEW_W / 4) {
		show(false);
	}
	pulling = false;
}

bool coverflow_drag_active(void) { return pull_committed; }

static void pull_over_cb(void *unused) {
	(void)unused;
	pull_committed = false;
}

static void edge_drag_cb(lv_event_t *e) {
	static lv_point_t start;
	static bool tracking;
	lv_indev_t *indev = lv_indev_active();
	lv_event_code_t code = lv_event_get_code(e);
	if (!indev) {
		return;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);
	if (code == LV_EVENT_PRESSED) {
		start = p;
		tracking = p.y >= (int)(uintptr_t)lv_event_get_user_data(e);
		return;
	}
	if (!tracking) {
		return;
	}
	int dx = p.x - start.x, dy = p.y - start.y;
	if (code == LV_EVENT_PRESSING) {
		if (!pull_committed && -dy > 12 && -dy > LV_ABS(dx)) {
			tracking = pull_committed = coverflow_drag_begin();
		}
		coverflow_drag_update(dy);
		return;
	}
	tracking = false;
	if (pull_committed) {
		coverflow_drag_end();
		lv_async_call(pull_over_cb, NULL); // after the tap this would otherwise have been
	}
}

void coverflow_attach_edge(lv_obj_t *obj, gui_config_t *cfg) {
	if (!obj) {
		return;
	}
	void *edge = (void *)(uintptr_t)(cfg->screen_height - 72);
	static const lv_event_code_t CODES[] = {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST};
	for (size_t i = 0; i < sizeof(CODES) / sizeof(CODES[0]); i++) {
		lv_obj_add_event_cb(obj, edge_drag_cb, CODES[i], edge);
	}
}

// ---------------------------------------------------------------------------
// Building
// ---------------------------------------------------------------------------

void coverflow_init(gui_config_t *cfg) {
	usable = cfg->screen_width == VIEW_H && cfg->screen_height == VIEW_W;
	if (!usable) {
		return;
	}
	root = lv_obj_create(lv_layer_top());
	lv_obj_remove_style_all(root);
	lv_obj_set_size(root, VIEW_H, VIEW_W);
	lv_obj_set_scrollable(root, false);
	lv_obj_set_clickable(root, true);
	lv_obj_set_hidden(root, true);
	static const lv_event_code_t CODES[] = {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST};
	for (size_t i = 0; i < sizeof(CODES) / sizeof(CODES[0]); i++) {
		lv_obj_add_event_cb(root, touch_cb, CODES[i], NULL);
	}
	image = lv_image_create(root);

	stage = lv_obj_create(NULL);
	plate = lv_obj_create(stage);
	lv_obj_remove_style_all(plate);
	lv_obj_set_style_bg_color(plate, lv_color_white(), 0);
	lv_obj_set_style_bg_opa(plate, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(plate, false);
	plate_label = lv_label_create(plate);
	lv_label_set_long_mode(plate_label, LV_LABEL_LONG_DOT);
	lv_obj_set_style_text_color(plate_label, lv_color_black(), 0);

	bar = lv_obj_create(stage);
	lv_obj_remove_style_all(bar);
	lv_obj_set_size(bar, VIEW_W, BAR_H);
	lv_obj_set_scrollable(bar, false);
	lv_obj_add_event_cb(bar, bar_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
	bar_title = lv_label_create(bar);
	lv_obj_set_style_text_font(bar_title, &font_ipod_sub, 0);
	lv_obj_set_style_text_color(bar_title, lv_color_hex(0x0c0c0c), 0);
	lv_label_set_text(bar_title, tr("cover_flow"));
	lv_obj_align(bar_title, LV_ALIGN_TOP_MID, 0, base_to_top(&font_ipod_sub, 15));
	ipodmarks_build(&marks, bar, lv_color_hex(0x3c3f42), true);
	lv_obj_set_pos(marks.battery, 288, 4);

	for (size_t i = 0; i < sizeof(rowtexts) / sizeof(rowtexts[0]); i++) {
		rowtexts[i].index = -1;
	}
	caption.index = caption_was.index = -1;
	beat = lv_timer_create(beat_cb, FRAME_MS, NULL);
	lv_timer_pause(beat);
	power_pause_in_standby(beat);
	power_set_double_press_hook(coverflow_double_press);
	coverloader_start();
}
