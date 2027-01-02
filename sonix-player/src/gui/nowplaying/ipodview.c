#include "ipodview.h"

#include <stdio.h>
#include <string.h>

#include "lvgl/src/misc/cache/instance/lv_image_cache.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"

#define SCREEN_W 240
#define SIDE ((SCREEN_W - IPODVIEW_ART) / 2) // the rim's width

// Where each line of type stands: its baseline, from the top of its piece.
#define BAR_BASE 17
#define TITLE_BASE 19
#define ARTIST_BASE 35
#define CLOCK_BASE 51
#define TEXT_W (SCREEN_W - 2 * 10)
#define CLOCK_LEFT 13 // from the edges to the clocks
#define CLOCK_RIGHT 12

#define TRACK_LEFT 47
#define TRACK_RIGHT 193
#define TRACK_Y 43
#define TRACK_H 9
#define TRACK_GAP_LEFT 9
#define TRACK_GAP_RIGHT 6

#define MARK_Y 7
#define PLAY_X 195
#define BATTERY_X 209

#define BAR_INK lv_color_hex(0xdcdfe4)
#define MARK_INK lv_color_hex(0xd8d9db)
#define INK lv_color_white()
#define STAR_INK lv_color_hex(0xf6d32d)
#define MODE_INK lv_color_hex(0x4aa8f0)

#define ROW_GLYPH 26

// The bar, row by row down its middle, the rim's two rows first and the dark
// line it ends on last.
static const uint32_t BAR_ROWS[IPODVIEW_BAR_H] = {
	0x63686c, 0x71767a, 0x8a8e92, 0x898c8f, 0x878a8e, 0x85898c, 0x84888b, 0x828689, 0x808488, 0x7e8286, 0x7d8184,
	0x7c8083, 0x7b7f82, 0x797d80, 0x767a7d, 0x74787b, 0x727679, 0x707478, 0x6f7377, 0x6e7276, 0x6c6e73, 0x53565c};
// It goes dark towards its ends, by as much on every row: how much less light
// there is than in the middle, at these places along it.
static const uint8_t BAR_FALL[][2] = {{2, 50},	 {6, 47},	{10, 42},  {14, 37}, {18, 33}, {22, 29},	{26, 24}, {30, 20},
									  {36, 14},	 {42, 9},	{48, 6},   {54, 3},	 {62, 0},  {176, 1},	{182, 3}, {188, 6},
									  {193, 11}, {201, 17}, {208, 22}, {220, 33}, {233, 43}, {237, 39}};
// The rim beside the sleeve, its outer pixel and its inner one, and under the
// panel.
static const uint32_t RIM_LEFT[SIDE] = {0x282a2d, 0x2f353f};
static const uint32_t RIM_RIGHT[SIDE] = {0x454c51, 0x272a34};
static const uint32_t RIM_FOOT[SIDE] = {0x2c3139, 0x363a43};

// How much of the sleeve the panel gives back, in thousandths, down the panel.
static const uint16_t MIRROR[][2] = {{0, 590},	{5, 530},  {9, 490},  {13, 430}, {17, 400}, {21, 365},
									 {27, 325}, {33, 270}, {39, 240}, {53, 160}, {59, 140}};

// The progress bar: two bands of blue glass over white porcelain.
static const uint32_t FILL_ROWS[TRACK_H] = {0xdbecfe, 0xc3d8ed, 0xb0cae1, 0x96c0ea, 0x4679b2,
											0x5186ba, 0x4f92c6, 0x4ba4dc, 0x5099c6};
static const uint32_t TRACK_ROWS[TRACK_H] = {0xfdfeff, 0xfbf7f8, 0xf7f9f8, 0xf3f7f6, 0xedecea,
											 0xe8e7e5, 0xeceaeb, 0xf3f2f7, 0xe5e6eb};

// There is one of these, like the player it belongs to.
static uint16_t bar_pixels[IPODVIEW_BAR_H][SCREEN_W];
static uint16_t panel_pixels[IPODVIEW_PANEL_H][SCREEN_W];
static lv_image_dsc_t bar_image, panel_image;
static lv_obj_t *panel_ground;
static ipodmarks_t marks;
static lv_obj_t *bar_title;
static lv_obj_t *elapsed_label, *left_label, *note_label;
static lv_obj_t *fav_icon, *mode_icon, *more_icon, *speed_label;
static int clock_chars; // the clocks' length the bar was last fitted to

static bool outside_latin(const char *text) {
	for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
		if (*p >= 0xe1 && *p <= 0xed) {
			return true; // U+1000 and up, short of the private letters
		}
	}
	return false;
}

// The bold lines have a bold face for the Latin alphabets and none for Korean,
// Japanese or Chinese. Those are drawn a second time one pixel to the right, a
// little lighter: the stems thicken and the letters keep their shapes. It
// follows the line wherever it scrolls, being added to the same draw.
static void embolden_cb(lv_event_t *e) {
	lv_draw_task_t *task = lv_event_get_draw_task(e);
	lv_draw_label_dsc_t *dsc = lv_draw_task_get_label_dsc(task);
	if (!dsc || !dsc->base.layer || !outside_latin(lv_label_get_text(lv_event_get_target_obj(e)))) {
		return;
	}
	lv_draw_label_dsc_t again = *dsc;
	again.base.obj = NULL; // or this draw would ask for a third
	again.opa = (lv_opa_t)((again.opa * 200) >> 8);
	lv_area_t area;
	lv_draw_task_get_area(task, &area);
	lv_area_move(&area, 1, 0);
	lv_draw_label(dsc->base.layer, &again, &area);
}

static uint16_t rgb565(int r, int g, int b) {
	r = LV_CLAMP(0, r, 255), g = LV_CLAMP(0, g, 255), b = LV_CLAMP(0, b, 255);
	return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}

static uint16_t rgb565_of(uint32_t rgb) { return rgb565((int)(rgb >> 16), (int)(rgb >> 8 & 255), (int)(rgb & 255)); }

static void image_over(lv_image_dsc_t *dsc, uint16_t *pixels, int h) {
	memset(dsc, 0, sizeof(*dsc));
	dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
	dsc->header.cf = LV_COLOR_FORMAT_RGB565;
	dsc->header.w = SCREEN_W;
	dsc->header.h = (uint32_t)h;
	dsc->header.stride = SCREEN_W * sizeof(uint16_t);
	dsc->data = (const uint8_t *)pixels;
	dsc->data_size = (uint32_t)(h * SCREEN_W) * sizeof(uint16_t);
}

static void bar_paint(void) {
	for (int y = 0; y < IPODVIEW_BAR_H; y++) {
		int r = (int)(BAR_ROWS[y] >> 16), g = (int)(BAR_ROWS[y] >> 8 & 255), b = (int)(BAR_ROWS[y] & 255);
		size_t i = 1;
		for (int x = SIDE; x < SCREEN_W - SIDE; x++) {
			while (i + 1 < sizeof(BAR_FALL) / sizeof(BAR_FALL[0]) && x > BAR_FALL[i][0]) {
				i++;
			}
			const uint8_t *from = BAR_FALL[i - 1], *to = BAR_FALL[i];
			int fall = from[1] + (to[1] - from[1]) * (x - from[0]) / (to[0] - from[0]);
			bar_pixels[y][x] = rgb565(r - fall, g - fall, b - fall);
		}
		for (int x = 0; x < SIDE; x++) {
			bar_pixels[y][x] = rgb565_of(RIM_LEFT[x]);
			bar_pixels[y][SCREEN_W - SIDE + x] = rgb565_of(RIM_RIGHT[x]);
		}
	}
	image_over(&bar_image, &bar_pixels[0][0], IPODVIEW_BAR_H);
}

// One pixel of the sleeve, `x` and `y` from the corner of its square, the
// picture standing in the middle of it.
static void sleeve_pixel(const lv_image_dsc_t *cover, lv_color_t ground, int x, int y, int *r, int *g, int *b) {
	*r = ground.red, *g = ground.green, *b = ground.blue;
	if (!cover) {
		return;
	}
	x -= (IPODVIEW_ART - (int)cover->header.w) / 2;
	y -= (IPODVIEW_ART - (int)cover->header.h) / 2;
	if (x < 0 || y < 0 || x >= (int)cover->header.w || y >= (int)cover->header.h) {
		return;
	}
	const uint8_t *at = cover->data + (size_t)y * cover->header.stride;
	if (cover->header.cf == LV_COLOR_FORMAT_RGB565) {
		uint16_t c = ((const uint16_t *)at)[x];
		*r = (c >> 11) * 255 / 31, *g = (c >> 5 & 63) * 255 / 63, *b = (c & 31) * 255 / 31;
	} else if (cover->header.cf == LV_COLOR_FORMAT_XRGB8888 || cover->header.cf == LV_COLOR_FORMAT_ARGB8888) {
		*b = at[4 * x], *g = at[4 * x + 1], *r = at[4 * x + 2];
	} else if (cover->header.cf == LV_COLOR_FORMAT_RGB888) {
		*b = at[3 * x], *g = at[3 * x + 1], *r = at[3 * x + 2];
	}
}

static void panel_paint(const lv_image_dsc_t *cover, lv_color_t ground) {
	size_t i = 1;
	for (int y = 0; y < IPODVIEW_PANEL_H - SIDE; y++) {
		while (i + 1 < sizeof(MIRROR) / sizeof(MIRROR[0]) && y > MIRROR[i][0]) {
			i++;
		}
		const uint16_t *from = MIRROR[i - 1], *to = MIRROR[i];
		int light = from[1] + (to[1] - from[1]) * (y - from[0]) / (to[0] - from[0]);
		for (int x = 0; x < SIDE; x++) {
			panel_pixels[y][x] = rgb565_of(RIM_LEFT[x]);
			panel_pixels[y][SCREEN_W - SIDE + x] = rgb565_of(RIM_RIGHT[x]);
		}
		for (int x = 0; x < IPODVIEW_ART; x++) {
			int r, g, b;
			sleeve_pixel(cover, ground, x, IPODVIEW_ART - 1 - y, &r, &g, &b);
			panel_pixels[y][SIDE + x] = rgb565(r * light / 1000, g * light / 1000, b * light / 1000);
		}
	}
	for (int y = 0; y < SIDE; y++) {
		for (int x = 0; x < SCREEN_W; x++) {
			panel_pixels[IPODVIEW_PANEL_H - SIDE + y][x] = rgb565_of(RIM_FOOT[y]);
		}
	}
	image_over(&panel_image, &panel_pixels[0][0], IPODVIEW_PANEL_H);
}

void ipodview_set_cover(ipodview_t *view, const lv_image_dsc_t *cover, lv_color_t ground) {
	if (!view->panel) {
		return;
	}
	panel_paint(cover, ground);
	lv_image_cache_drop(&panel_image);
	lv_obj_invalidate(panel_ground);
}

static lv_obj_t *piece(lv_obj_t *parent, int w, int h) {
	lv_obj_t *obj = lv_obj_create(parent);
	lv_obj_remove_style_all(obj);
	lv_obj_set_size(obj, w, h);
	lv_obj_set_scrollable(obj, false);
	lv_obj_set_clickable(obj, false);
	return obj;
}

static lv_obj_t *line(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, bool bold) {
	lv_obj_t *label = lv_label_create(parent);
	lv_label_set_text(label, "");
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_style_text_color(label, color, 0);
	if (bold) {
		lv_obj_set_send_draw_task_events(label, true);
		lv_obj_add_event_cb(label, embolden_cb, LV_EVENT_DRAW_TASK_ADDED, NULL);
	}
	return label;
}

static lv_obj_t *glyph(lv_obj_t *parent, const lv_image_dsc_t *src, int px) {
	lv_obj_t *icon = lv_image_create(parent);
	lv_obj_set_size(icon, px, px);
	lv_image_set_src(icon, src);
	theme_icon_fit_scale(icon, src, px);
	lv_obj_set_style_image_recolor(icon, INK, 0);
	lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
	return icon;
}

static void glyph_set(lv_obj_t *icon, const lv_image_dsc_t *src, int px) {
	if (lv_image_get_src(icon) != src) {
		lv_image_set_src(icon, src);
		theme_icon_fit_scale(icon, src, px);
	}
}

static void text_set(lv_obj_t *label, const char *text) {
	if (strcmp(lv_label_get_text(label), text) != 0) {
		lv_label_set_text(label, text);
	}
}

// The top of a label whose letters stand on `base`.
static int line_top(lv_obj_t *label, int base) {
	const lv_font_t *font = lv_obj_get_style_text_font(label, 0);
	return base - (lv_font_get_line_height(font) - font->base_line);
}

static lv_obj_t *ground(lv_obj_t *parent, const lv_image_dsc_t *src) {
	lv_obj_t *image = lv_image_create(parent);
	lv_image_set_src(image, src);
	lv_obj_set_pos(image, 0, 0);
	return image;
}

// --- the bar ---

static void bar_build(ipodview_t *view, lv_obj_t *parent) {
	view->bar = piece(parent, SCREEN_W, IPODVIEW_BAR_H);
	lv_obj_set_pos(view->bar, 0, 0);
	bar_paint();
	ground(view->bar, &bar_image);

	bar_title = line(view->bar, &font_ipod_bar, BAR_INK, true);
	lv_label_set_text(bar_title, tr("keymap_player"));
	lv_obj_set_style_max_width(bar_title, 130, 0);
	lv_label_set_long_mode(bar_title, LV_LABEL_LONG_CLIP);

	ipodmarks_build(&marks, view->bar, MARK_INK, false);
	lv_obj_set_pos(marks.play, PLAY_X, MARK_Y);
	lv_obj_set_pos(marks.battery, BATTERY_X, MARK_Y);

	// The sleeve's own stretch of the rim, which goes with the bar.
	for (int side = 0; side < 2; side++) {
		view->edge[side] = piece(parent, SIDE, IPODVIEW_ART);
		lv_obj_set_pos(view->edge[side], side ? SCREEN_W - SIDE : 0, IPODVIEW_BAR_H);
		for (int x = 0; x < SIDE; x++) {
			lv_obj_t *column = piece(view->edge[side], 1, IPODVIEW_ART);
			lv_obj_set_pos(column, x, 0);
			lv_obj_set_style_bg_color(column, lv_color_hex(side ? RIM_RIGHT[x] : RIM_LEFT[x]), 0);
			lv_obj_set_style_bg_opa(column, LV_OPA_COVER, 0);
		}
	}
}

void ipodview_set_status(ipodview_t *view, const ipodmarks_status_t *status) {
	(void)view;
	ipodmarks_set(&marks, status);
	lv_obj_set_pos(marks.wifi, 7, 5);
	lv_obj_set_pos(marks.bt, status->wifi_on ? 24 : 7, 5);
}

// --- the panel ---

static lv_obj_t *row_button(lv_obj_t *row) {
	lv_obj_t *btn = piece(row, 48, IPODVIEW_PANEL_H - 8);
	lv_obj_set_clickable(btn, true);
	lv_obj_set_style_radius(btn, 10, 0);
	lv_obj_set_style_bg_color(btn, INK, 0);
	lv_obj_set_style_bg_opa(btn, LV_OPA_20, LV_STATE_PRESSED);
	return btn;
}

static void track_draw_cb(lv_event_t *e) {
	lv_obj_t *slider = lv_event_get_target_obj(e);
	int w = lv_obj_get_width(slider);
	int done = (int)((lv_slider_get_value(slider) * w + 500) / 1000);
	for (int y = 0; y < TRACK_H; y++) {
		ipodmarks_rect(e, 0, y, done, 1, FILL_ROWS[y], LV_OPA_COVER);
		ipodmarks_rect(e, done, y, w - done, 1, TRACK_ROWS[y], LV_OPA_COVER);
	}
}

static void panel_build(ipodview_t *view, lv_obj_t *parent) {
	view->panel = piece(parent, SCREEN_W, IPODVIEW_PANEL_H);
	lv_obj_set_pos(view->panel, 0, IPODVIEW_BAR_H + IPODVIEW_ART);
	panel_paint(NULL, lv_color_black());
	panel_ground = ground(view->panel, &panel_image);
	view->words = piece(view->panel, SCREEN_W, IPODVIEW_PANEL_H);
	lv_obj_set_pos(view->words, 0, 0);

	view->title = line(view->words, &font_ipod_title, INK, true);
	lv_obj_set_width(view->title, TEXT_W);
	lv_obj_set_style_text_align(view->title, LV_TEXT_ALIGN_CENTER, 0);
	scrolltext_apply(view->title);

	// As wide as the name it says, so that a tap beside it is the panel's.
	view->artist = line(view->words, &font_ipod_artist, INK, false);
	lv_obj_set_width(view->artist, LV_SIZE_CONTENT);
	lv_obj_set_style_max_width(view->artist, TEXT_W, 0);
	scrolltext_apply(view->artist);

	elapsed_label = line(view->words, &font_ipod_clock, INK, false);
	left_label = line(view->words, &font_ipod_clock, INK, false);
	note_label = line(view->words, &font_ipod_clock, INK, true);
	lv_obj_set_hidden(note_label, true);

	view->slider = lv_slider_create(view->words);
	lv_obj_remove_style_all(view->slider);
	lv_slider_set_range(view->slider, 0, 1000);
	lv_obj_set_height(view->slider, TRACK_H);
	lv_obj_add_event_cb(view->slider, track_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
	lv_obj_set_ext_click_area(view->slider, 9);

	view->row = piece(view->panel, SCREEN_W, IPODVIEW_PANEL_H);
	lv_obj_set_pos(view->row, 0, 0);
	lv_obj_set_flex_flow(view->row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(view->row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_hidden(view->row, true);

	view->fav_btn = row_button(view->row);
	fav_icon = glyph(view->fav_btn, &icon_star, ROW_GLYPH);
	lv_obj_center(fav_icon);
	view->mode_btn = row_button(view->row);
	mode_icon = glyph(view->mode_btn, &icon_repeat_off, ROW_GLYPH);
	lv_obj_center(mode_icon);
	view->speed_btn = row_button(view->row);
	speed_label = line(view->speed_btn, &font_ipod_title, INK, false);
	lv_obj_center(speed_label);
	view->more_btn = row_button(view->row);
	more_icon = glyph(view->more_btn, &icon_ellipsis_vertical, ROW_GLYPH);
	lv_obj_center(more_icon);
}

// A clock the way the original wrote it: no leading zero on the minutes.
static void clock_text(char *out, size_t size, const char *sign, double seconds) {
	int s = seconds > 0 ? (int)seconds : 0;
	if (s >= 3600) {
		snprintf(out, size, "%s%d:%02d:%02d", sign, s / 3600, s / 60 % 60, s % 60);
	} else {
		snprintf(out, size, "%s%d:%02d", sign, s / 60, s % 60);
	}
}

// The bar takes what the clocks leave. They are measured as rows of zeros and
// only when they gain or lose a figure, so it does not breathe with the digits.
static void slider_fit(ipodview_t *view, int chars) {
	const lv_font_t *font = lv_obj_get_style_text_font(left_label, 0);
	const char *widest = chars > 6 ? "-0:00:00" : chars > 5 ? "-00:00" : "-0:00";
	lv_point_t left, right;
	lv_text_get_size(&left, widest + 1, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
	lv_text_get_size(&right, widest, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
	int from = LV_MAX(TRACK_LEFT, CLOCK_LEFT + (int)left.x + TRACK_GAP_LEFT);
	int to = LV_MIN(TRACK_RIGHT, SCREEN_W - CLOCK_RIGHT - (int)right.x - TRACK_GAP_RIGHT);
	lv_obj_set_width(view->slider, to - from);
	lv_obj_set_pos(view->slider, from, TRACK_Y);
}

void ipodview_set_progress(ipodview_t *view, double elapsed, double length, int value) {
	if (elapsed > length) {
		elapsed = length;
	}
	char text[24];
	clock_text(text, sizeof(text), "", elapsed);
	text_set(elapsed_label, text);
	// Whole seconds from the whole length: the two clocks tick together.
	clock_text(text, sizeof(text), "-", (double)((int)length - (int)elapsed));
	text_set(left_label, text);

	clock_text(text, sizeof(text), "-", length);
	int chars = (int)strlen(text);
	if (chars != clock_chars) {
		clock_chars = chars;
		slider_fit(view, chars);
	}
	if (value >= 0 && value != lv_slider_get_value(view->slider)) {
		lv_slider_set_value(view->slider, value, LV_ANIM_OFF);
	}
}

void ipodview_set_live(ipodview_t *view, bool live, const char *note) {
	lv_obj_set_hidden(view->slider, live);
	lv_obj_set_hidden(elapsed_label, live);
	lv_obj_set_hidden(left_label, live);
	text_set(note_label, note ? note : "");
	lv_obj_set_hidden(note_label, !live || !note || !note[0]);
}

void ipodview_set_names(ipodview_t *view, const char *title, const char *artist) {
	scrolltext_set(view->title, title);
	scrolltext_set(view->artist, artist);
}

void ipodview_set_buttons(ipodview_t *view, const ipodview_buttons_t *b) {
	lv_obj_set_hidden(view->fav_btn, !b->fav);
	if (b->fav) {
		glyph_set(fav_icon, b->fav, ROW_GLYPH);
		lv_obj_set_style_image_recolor(fav_icon, b->starred ? STAR_INK : INK, 0);
	}
	lv_obj_set_hidden(view->mode_btn, !b->mode);
	if (b->mode) {
		glyph_set(mode_icon, b->mode, ROW_GLYPH);
		lv_obj_set_style_image_recolor(mode_icon, b->mode_on ? MODE_INK : INK, 0);
	}
	lv_obj_set_hidden(view->speed_btn, !b->speed);
	if (b->speed) {
		text_set(speed_label, b->speed);
	}
	lv_obj_set_hidden(view->more_btn, !b->more);
	if (b->more) {
		glyph_set(more_icon, b->more, ROW_GLYPH);
	}
}

void ipodview_show_row(ipodview_t *view, bool on) {
	lv_obj_set_hidden(view->row, !on);
	lv_obj_set_hidden(view->words, on);
}

void ipodview_fonts_changed(ipodview_t *view) {
	if (!view->panel) {
		return;
	}
	lv_obj_align(bar_title, LV_ALIGN_TOP_MID, 0, line_top(bar_title, BAR_BASE));
	lv_obj_align(view->title, LV_ALIGN_TOP_MID, 0, line_top(view->title, TITLE_BASE));
	lv_obj_align(view->artist, LV_ALIGN_TOP_MID, 0, line_top(view->artist, ARTIST_BASE));
	lv_obj_align(elapsed_label, LV_ALIGN_TOP_LEFT, CLOCK_LEFT, line_top(elapsed_label, CLOCK_BASE));
	lv_obj_align(left_label, LV_ALIGN_TOP_RIGHT, -CLOCK_RIGHT, line_top(left_label, CLOCK_BASE));
	lv_obj_align(note_label, LV_ALIGN_TOP_MID, 0, line_top(note_label, CLOCK_BASE));
	slider_fit(view, clock_chars);
}

void ipodview_show(ipodview_t *view, bool on) {
	if (on) {
		text_set(bar_title, tr("keymap_player")); // the language may have changed since
	} else {
		ipodview_show_row(view, false);
	}
	lv_obj_set_hidden(view->bar, !on);
	lv_obj_set_hidden(view->panel, !on);
	lv_obj_set_hidden(view->edge[0], !on);
	lv_obj_set_hidden(view->edge[1], !on);
}

void ipodview_build(ipodview_t *view, lv_obj_t *parent) {
	bar_build(view, parent);
	panel_build(view, parent);
	ipodview_fonts_changed(view);
	ipodview_show(view, false);
}
