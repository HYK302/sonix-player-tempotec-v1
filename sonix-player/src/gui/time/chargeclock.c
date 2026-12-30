#include "chargeclock.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lvgl/src/misc/cache/instance/lv_image_cache.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/settings/screensaver.h"
#include "src/gui/shell/theme.h"
#include "src/gui/time/datetext.h"
#include "src/gui/time/timepage.h"
#include "src/gui/video/videoplayer_ui.h"
#include "src/gui/weather/weatherpage.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/alarmclock.h"
#include "src/system/device/clock.h"
#include "src/system/device/power.h"
#include "src/system/playback/device_state.h"

// The interface stays upright; only this picture is turned. It is drawn in two
// steps, both in the pixels of the panel:
//
//   face    everything that stands still. The texts are LVGL labels on a page
//           of their own that is never shown, photographed on its side; the
//           small pictures and the unlit segments are drawn here.
//   frame   what is on the glass: the face with the lit segments over it.
//
// Twice a second the time is looked at. A digit that has changed is put back from
// the face and lit anew, and only its box goes to the panel.

#define FACTS_MS 900 // the texts are looked at no more often than this

// The display, in pixels of a picture 240 high: hours and minutes large, the
// seconds small at their foot.
#define BIG_W 46
#define BIG_H 100
#define BIG_PEN 10.5f
#define BIG_GAP 9
#define COLON_W 26
#define SMALL_W 21
#define SMALL_H 42
#define SMALL_PEN 4.6f
#define SMALL_GAP 5
#define SMALL_FROM 12 // the last minute to the first second
#define LEAN 0.09f	  // to the right, for every pixel up

#define COLOR_GROUND lv_color_black()

// Everything on it is the theme's accent, brighter or dimmer. In percent.
#define COLOR_LIT shade(100)
#define COLOR_UNLIT shade(11)
#define COLOR_DATE shade(75)
#define COLOR_QUIET shade(50)

static lv_obj_t *root;	  // on the top layer, over whatever page is open
static lv_obj_t *picture; // shows `frame`; there only while the clock is
static lv_draw_buf_t *face, *frame;
static lv_timer_t *tick_timer;

static lv_obj_t *stage; // a screen that is never loaded: the texts, upright
static lv_obj_t *sheet, *date_label, *percent_label, *alarm_label, *weather_label, *half_label;

static int wide, high; // the picture as it is looked at: 320 x 240
static float unit;	   // one pixel of that size
static bool turned; // "Rotate screen" turns the whole panel, so this turns back

typedef struct {
	char date[64], percent[8], alarm[64], weather[16];
	char half[4]; // of the day: AM, PM, or nothing with 24 hours
	const lv_image_dsc_t *weather_picture; // NULL: nothing to tell
	int level; // of the battery, -1 unknown
	bool charging;
} facts_t;
static facts_t shown;
static uint32_t facts_at;

// What is lit: a bit for each segment, the top one first, then round clockwise,
// the middle one last.
#define DIGITS 6
typedef struct {
	uint8_t digit[DIGITS]; // hours, minutes, seconds
	bool colon;
} lit_t;
static lit_t lit_shown;

static lv_color_t shade(int percent) {
	return lv_color_mix(theme()->accent, COLOR_GROUND, (uint8_t)(percent * 255 / 100));
}

// ---------------------------------------------------------------------------
// Pixels. Coordinates are those of the picture; the turn happens in pixel().
// ---------------------------------------------------------------------------

// The port is at the player's lower edge. Stood up with that edge to the right,
// the panel's top is on the left and its right side is up.
static inline uint16_t *pixel(lv_draw_buf_t *buf, int x, int y) {
	int px = turned ? y : high - 1 - y;
	int py = turned ? wide - 1 - x : x;
	return (uint16_t *)(void *)(buf->data + (size_t)py * buf->header.stride) + px;
}

static inline void blend(uint16_t *p, lv_color_t c, float cover) {
	int a = (int)(cover * 256.0f);
	int r = (*p >> 8) & 0xf8, g = (*p >> 3) & 0xfc, b = (*p << 3) & 0xf8;
	r += (c.red - r) * a / 256;
	g += (c.green - g) * a / 256;
	b += (c.blue - b) * a / 256;
	*p = (uint16_t)((r & 0xf8) << 8 | (g & 0xfc) << 3 | b >> 3);
}

// The part of `b` inside `clip`; false when there is none.
static bool cut(lv_area_t *b, const lv_area_t *clip) {
	b->x1 = LV_MAX(b->x1, clip->x1);
	b->y1 = LV_MAX(b->y1, clip->y1);
	b->x2 = LV_MIN(b->x2, clip->x2);
	b->y2 = LV_MIN(b->y2, clip->y2);
	return b->x1 <= b->x2 && b->y1 <= b->y2;
}

static lv_area_t whole(void) { return (lv_area_t){0, 0, wide - 1, high - 1}; }

// A box around two points, kept inside the picture.
static lv_area_t box_of(float ax, float ay, float bx, float by, float margin) {
	lv_area_t b = {(int32_t)floorf(fminf(ax, bx) - margin), (int32_t)floorf(fminf(ay, by) - margin),
				   (int32_t)ceilf(fmaxf(ax, bx) + margin), (int32_t)ceilf(fmaxf(ay, by) + margin)};
	lv_area_t all = whole();
	cut(&b, &all);
	return b;
}

// A line `thick` wide with round ends; from a point to itself it is a dot.
static void line(lv_draw_buf_t *buf, const lv_area_t *clip, float ax, float ay, float bx, float by, float thick,
				 lv_color_t c) {
	float r = thick / 2;
	lv_area_t box = box_of(ax, ay, bx, by, r + 1);
	if (!cut(&box, clip)) {
		return;
	}
	float dx = bx - ax, dy = by - ay;
	float len2 = dx * dx + dy * dy;
	float outer = (r + 0.5f) * (r + 0.5f);
	for (int y = box.y1; y <= box.y2; y++) {
		for (int x = box.x1; x <= box.x2; x++) {
			float ex = (float)x - ax, ey = (float)y - ay;
			float t = len2 > 0 ? (ex * dx + ey * dy) / len2 : 0;
			t = LV_CLAMP(0.0f, t, 1.0f);
			ex -= t * dx;
			ey -= t * dy;
			float d2 = ex * ex + ey * ey;
			if (d2 < outer) {
				float cover = r + 0.5f - sqrtf(d2);
				blend(pixel(buf, x, y), c, LV_MIN(cover, 1.0f));
			}
		}
	}
}

static void ring(lv_draw_buf_t *buf, const lv_area_t *clip, float cx, float cy, float r, float thick, lv_color_t c) {
	lv_area_t box = box_of(cx, cy, cx, cy, r + thick);
	if (!cut(&box, clip)) {
		return;
	}
	for (int y = box.y1; y <= box.y2; y++) {
		for (int x = box.x1; x <= box.x2; x++) {
			float cover = thick / 2 + 0.5f - fabsf(hypotf((float)x - cx, (float)y - cy) - r);
			if (cover > 0) {
				blend(pixel(buf, x, y), c, LV_MIN(cover, 1.0f));
			}
		}
	}
}

// ---------------------------------------------------------------------------
// The digits
// ---------------------------------------------------------------------------

typedef struct {
	float x, y, w, h, pen; // the outside, before it leans
} cell_t;

static float mid_y(void) { return (float)(high - 1) / 2; }

static float left_edge(void) {
	const float all = 4 * BIG_W + 2 * BIG_GAP + COLON_W + SMALL_FROM + 2 * SMALL_W + SMALL_GAP;
	return ((float)(wide - 1) - all * unit) / 2;
}

static cell_t cell_of(int i) {
	float x = i * BIG_W + (i + 1) / 2 * BIG_GAP + i / 2 * COLON_W, foot = mid_y() + BIG_H * unit / 2;
	if (i < 4) {
		return (cell_t){left_edge() + x * unit, foot - BIG_H * unit, BIG_W * unit, BIG_H * unit, BIG_PEN * unit};
	}
	x = 4 * BIG_W + 2 * BIG_GAP + COLON_W + SMALL_FROM + (i - 4) * (SMALL_W + SMALL_GAP);
	return (cell_t){left_edge() + x * unit, foot - SMALL_H * unit, SMALL_W * unit, SMALL_H * unit, SMALL_PEN * unit};
}

static cell_t colon_cell(void) {
	const float aside = 6; // clear of the digits
	return (cell_t){left_edge() + (2 * BIG_W + BIG_GAP + aside) * unit, mid_y() - BIG_H * unit / 2, (COLON_W - 2 * aside) * unit,
					BIG_H * unit, BIG_PEN * unit};
}

static lv_area_t box_of_cell(const cell_t *c) {
	float up = (mid_y() - c->y) * LEAN, down = (mid_y() - c->y - c->h) * LEAN;
	return box_of(c->x + down, c->y, c->x + c->w + up, c->y + c->h, 1);
}

// A bar with its middle at (cx, cy), reaching `reach` from there to its points,
// along the line of writing or across it. The points are cut at 45 degrees, so two
// that meet at a corner leave a slit between them.
static void segment(lv_draw_buf_t *buf, float cx, float cy, float reach, float pen, bool upright, lv_color_t c) {
	float rx = upright ? pen / 2 : reach, ry = upright ? reach : pen / 2;
	float shift = (mid_y() - cy) * LEAN, more = ry * LEAN + 1;
	lv_area_t box = box_of(cx + shift - rx, cy - ry, cx + shift + rx, cy + ry, more);
	for (int y = box.y1; y <= box.y2; y++) {
		for (int x = box.x1; x <= box.x2; x++) {
			float dx = fabsf((float)x - (mid_y() - (float)y) * LEAN - cx), dy = fabsf((float)y - cy);
			float across = upright ? dx : dy;
			float cover = 0.5f - fmaxf(across - pen / 2, (dx + dy - reach) * 0.7071f);
			if (cover > 0) {
				blend(pixel(buf, x, y), c, LV_MIN(cover, 1.0f));
			}
		}
	}
}

// The middle of segment `s` of a digit.
static void segment_at(const cell_t *c, int s, float *x, float *y) {
	static const uint8_t COLUMN[7] = {1, 2, 2, 1, 0, 0, 1}, ROW[7] = {0, 1, 3, 4, 3, 1, 2}; // in halves and quarters
	*x = c->x + c->pen / 2 + (c->w - c->pen) * (float)COLUMN[s] / 2;
	*y = c->y + c->pen / 2 + (c->h - c->pen) * (float)ROW[s] / 4;
}

static void draw_digit(lv_draw_buf_t *buf, const cell_t *c, uint8_t segments, lv_color_t color) {
	for (int s = 0; s < 7; s++) {
		if (segments & 1 << s) {
			float x, y, slit = 0.08f * c->pen + 0.3f * unit;
			bool upright = s != 0 && s != 3 && s != 6;
			segment_at(c, s, &x, &y);
			segment(buf, x, y, (upright ? (c->h - c->pen) / 4 : (c->w - c->pen) / 2) - slit, c->pen, upright, color);
		}
	}
}

static void draw_colon(lv_draw_buf_t *buf, lv_color_t color) {
	cell_t c = colon_cell();
	lv_area_t all = whole();
	for (int side = -1; side <= 1; side += 2) {
		float y = mid_y() + (float)side * c.h * 0.17f, x = c.x + c.w / 2 + (mid_y() - y) * LEAN;
		line(buf, &all, x, y, x, y, 1.1f * c.pen, color);
	}
}

static bool read_time(lit_t *lit) {
	static const uint8_t SEGMENTS[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
	struct timespec ts;
	struct tm t;
	if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
		return false;
	}
	time_t now = ts.tv_sec;
	if (!localtime_r(&now, &t)) {
		return false;
	}
	bool h24 = clock_use_24h();
	int hour = h24 ? t.tm_hour : t.tm_hour % 12 ? t.tm_hour % 12 : 12;
	int number[3] = {hour, t.tm_min, t.tm_sec};
	memset(lit, 0, sizeof(*lit)); // compared whole
	for (int i = 0; i < DIGITS; i++) {
		lit->digit[i] = SEGMENTS[i % 2 ? number[i / 2] % 10 : number[i / 2] / 10 % 10];
	}
	if (!h24 && hour < 10) {
		lit->digit[0] = 0;
	}
	lit->colon = ts.tv_nsec < 500000000L;
	// Next at the coming half second.
	lv_timer_set_period(tick_timer, 501 - (uint32_t)(ts.tv_nsec / 1000000L) % 500);
	return true;
}

// The face again where `c` is, or with NULL everywhere. Along the lean: a square
// box around one digit has corners of the next one in it.
static void put_back(const cell_t *c) {
	lv_area_t all = c ? box_of_cell(c) : whole(), *box = &all;
	for (int y = box->y1; y <= box->y2; y++) {
		int x1 = box->x1, x2 = box->x2;
		if (c) {
			float left = c->x + (mid_y() - (float)y) * LEAN;
			x1 = LV_MAX(x1, (int)floorf(left - 1));
			x2 = LV_MIN(x2, (int)ceilf(left + c->w + 1));
		}
		for (int x = x1; x <= x2; x++) {
			*pixel(frame, x, y) = *pixel(face, x, y);
		}
	}
	lv_area_t on_panel = turned ? (lv_area_t){box->y1, wide - 1 - box->x2, box->y2, wide - 1 - box->x1}
								: (lv_area_t){high - 1 - box->y2, box->x1, high - 1 - box->y1, box->x2};
	lv_obj_invalidate_area(picture, &on_panel);
}

// Lights what differs from `lit_shown`, or with `all` everything.
static void paint_frame(const lit_t *lit, bool all) {
	if (all) {
		put_back(NULL);
	}
	for (int i = 0; i < DIGITS; i++) {
		if (all || lit->digit[i] != lit_shown.digit[i]) {
			cell_t c = cell_of(i);
			if (!all) {
				put_back(&c);
			}
			draw_digit(frame, &c, lit->digit[i], COLOR_LIT);
		}
	}
	if (all || lit->colon != lit_shown.colon) {
		cell_t c = colon_cell();
		if (!all) {
			put_back(&c);
		}
		if (lit->colon) {
			draw_colon(frame, COLOR_LIT);
		}
	}
	lit_shown = *lit;
}

// ---------------------------------------------------------------------------
// The face
// ---------------------------------------------------------------------------

// Capitals, for the letters the twelve languages of the interface use.
static void capitals(char *out, size_t size, const char *in) {
	size_t used = 0;
	while (*in) {
		unsigned c = (unsigned char)*in++;
		int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
		if (used + (size_t)more + 1 >= size) {
			break;
		}
		if (more == 1 && *in) {
			unsigned u = (c & 0x1f) << 6 | ((unsigned char)*in++ & 0x3f);
			if ((u >= 0xe0 && u <= 0xfe && u != 0xf7) || (u >= 0x430 && u <= 0x44f)) {
				u -= 0x20; // é, д
			} else if (u >= 0x450 && u <= 0x45f) {
				u -= 0x50; // і, ї
			} else if ((u >= 0x139 && u <= 0x148) || (u >= 0x179 && u <= 0x17e)) {
				u -= !(u & 1); // ł, ź: here the capitals are the odd ones
			} else if ((u >= 0x100 && u <= 0x17f) || (u >= 0x490 && u <= 0x4ff)) {
				u &= ~1u; // ś, ґ
			}
			out[used++] = (char)(0xc0 | u >> 6);
			out[used++] = (char)(0x80 | (u & 0x3f));
			continue;
		}
		out[used++] = (char)(c >= 'a' && c <= 'z' ? c - 0x20 : c);
		while (more-- > 0 && *in) {
			out[used++] = *in++;
		}
	}
	out[used] = '\0';
}

static void read_facts(facts_t *f) {
	memset(f, 0, sizeof(*f)); // compared whole
	struct tm now = {0};
	char text[64];
	if (alarmclock_now(&now)) {
		datetext_format(&now, text, sizeof(text));
		capitals(f->date, sizeof(f->date), text);
	}

	static device_state_t state; // too large for the stack
	device_state_get(&state);
	f->level = state.battery_percent[0] ? atoi(state.battery_percent) : -1;
	if (f->level >= 0) {
		snprintf(f->percent, sizeof(f->percent), "%d%%", LV_MIN(f->level, 100));
	}
	// As the status bar tells it: full, or held at the limit, is not charging.
	f->charging = state.battery_charging && f->level < 100 && !power_charging_held();

	// Only one that rings within a day: the time alone would be taken for that.
	int hour, minute;
	long left = alarmclock_next_alarm(&hour, &minute);
	if (left >= 0 && left <= 24 * 3600) {
		char at[16];
		clock_format_hm(at, sizeof(at), hour, minute);
		snprintf(f->alarm, sizeof(f->alarm), "%s %s", tr("alarm"), at);
	}

	if (!clock_use_24h()) {
		snprintf(f->half, sizeof(f->half), "%s", now.tm_hour < 12 ? "AM" : "PM");
	}

	int degrees;
	const lv_image_dsc_t *mask;
	if (weatherpage_current(&degrees, &mask, high >= 320)) {
		f->weather_picture = mask;
		snprintf(f->weather, sizeof(f->weather), "%d°C", degrees);
	}
}

// A mask, its middle at (cx, cy).
static void draw_mask(const lv_image_dsc_t *mask, float cx, float cy, lv_color_t c) {
	int w = (int)mask->header.w, h = (int)mask->header.h;
	int left = (int)lroundf(cx - (float)w / 2), top = (int)lroundf(cy - (float)h / 2);
	for (int y = LV_MAX(0, -top); y < h && top + y < high; y++) {
		for (int x = LV_MAX(0, -left); x < w && left + x < wide; x++) {
			blend(pixel(face, left + x, top + y), c, (float)mask->data[y * (int)mask->header.stride + x] / 255.0f);
		}
	}
}

static void draw_battery(const lv_area_t *all, float right, float y) {
	float w = 23 * unit, h = 11 * unit, x = right - 3 * unit - w;
	float x2 = x + w, y1 = y - h / 2, y2 = y + h / 2, pen = 1.2f * unit;
	line(face, all, x, y1, x2, y1, pen, COLOR_DATE);
	line(face, all, x, y2, x2, y2, pen, COLOR_DATE);
	line(face, all, x, y1, x, y2, pen, COLOR_DATE);
	line(face, all, x2, y1, x2, y2, pen, COLOR_DATE);
	line(face, all, right - unit / 2, y - 1.5f * unit, right - unit / 2, y + 1.5f * unit, 1.6f * unit, COLOR_DATE);
	float fill = h - 4.4f * unit;
	float x_end = x + 2 * unit + fill / 2 + (w - 4 * unit - fill) * (float)LV_CLAMP(0, shown.level, 100) / 100.0f;
	line(face, all, x + 2 * unit + fill / 2, y, x_end, y, fill, COLOR_QUIET);
	if (shown.charging) {
		const float bolt[4][2] = {{1.4f, -4.6f}, {-2.2f, 0.6f}, {2.2f, -0.6f}, {-1.4f, 4.6f}};
		for (int pass = 0; pass < 2; pass++) { // a dark edge first, to part it from the battery
			for (int i = 0; i < 3; i++) {
				line(face, all, x + w / 2 + bolt[i][0] * unit, y + bolt[i][1] * unit, x + w / 2 + bolt[i + 1][0] * unit,
					 y + bolt[i + 1][1] * unit, (pass ? 1.5f : 3.8f) * unit, pass ? COLOR_LIT : COLOR_GROUND);
			}
		}
	}
}

static void draw_alarm(const lv_area_t *all, float cx, float cy) {
	ring(face, all, cx, cy, 4.8f * unit, 1.4f * unit, COLOR_DATE);
	line(face, all, cx, cy, cx, cy - 2.8f * unit, 1.2f * unit, COLOR_DATE);
	line(face, all, cx, cy, cx + 2.0f * unit, cy + 1.0f * unit, 1.2f * unit, COLOR_DATE);
	for (int side = -1; side <= 1; side += 2) {
		float s = (float)side * unit;
		line(face, all, cx + 3.4f * s, cy - 6.8f * unit, cx + 6.4f * s, cy - 4.2f * unit, 1.6f * unit, COLOR_DATE);
		line(face, all, cx + 3.6f * s, cy + 4.2f * unit, cx + 5.0f * s, cy + 5.8f * unit, 1.4f * unit, COLOR_DATE);
	}
}

static float middle_y(lv_obj_t *label) {
	return (float)(lv_obj_get_y(label) + lv_obj_get_height(label) / 2);
}

static bool paint_face(void) {
	int edge = (int)(14 * unit), top = (int)(8 * unit);
	lv_label_set_text(percent_label, shown.percent);
	lv_label_set_text(alarm_label, shown.alarm);
	lv_label_set_text(weather_label, shown.weather);
	lv_label_set_text(date_label, shown.date);
	lv_label_set_text(half_label, shown.half);
	lv_obj_set_style_text_color(date_label, COLOR_DATE, 0);
	lv_obj_set_style_text_color(percent_label, COLOR_DATE, 0);
	lv_obj_set_style_text_color(alarm_label, COLOR_DATE, 0);
	lv_obj_set_style_text_color(weather_label, COLOR_DATE, 0);
	lv_obj_set_style_text_color(half_label, COLOR_LIT, 0);
	lv_obj_align(percent_label, LV_ALIGN_TOP_RIGHT, -edge, top);
	lv_obj_align(date_label, LV_ALIGN_TOP_LEFT, edge, top);
	lv_obj_align(alarm_label, LV_ALIGN_BOTTOM_LEFT, edge + (int)(19 * unit), -top);
	lv_obj_align(weather_label, LV_ALIGN_BOTTOM_RIGHT, -edge, -top);
	cell_t above = cell_of(4); // over the seconds, as high as the hours reach
	lv_obj_set_pos(half_label, (int)(above.x + 4 * unit), (int)(mid_y() - BIG_H * unit / 2));
	lv_obj_update_layout(sheet);
	int battery_right = (int)lv_obj_get_x(percent_label) - (int)(5 * unit);

	lv_draw_buf_t *photo = lv_snapshot_take(sheet, LV_COLOR_FORMAT_RGB565);
	if (!photo) {
		return false;
	}
	for (int y = 0; y < high; y++) {
		const uint16_t *row = (const uint16_t *)(const void *)(photo->data + (size_t)y * photo->header.stride);
		for (int x = 0; x < wide; x++) {
			*pixel(face, x, y) = row[x];
		}
	}
	lv_draw_buf_destroy(photo);

	lv_area_t all = whole();
	for (int i = 0; i < DIGITS; i++) {
		cell_t c = cell_of(i);
		draw_digit(face, &c, 0x7f, COLOR_UNLIT);
	}
	draw_colon(face, COLOR_UNLIT);
	if (shown.level >= 0) {
		draw_battery(&all, (float)battery_right, middle_y(percent_label));
	}
	if (shown.alarm[0]) {
		draw_alarm(&all, (float)edge + 7 * unit, middle_y(alarm_label));
	}
	if (shown.weather_picture) {
		float half = (float)shown.weather_picture->header.w / 2;
		draw_mask(shown.weather_picture, (float)lv_obj_get_x(weather_label) - 3 * unit - half, middle_y(weather_label), COLOR_DATE);
	}
	return true;
}

// ---------------------------------------------------------------------------
// Coming and going
// ---------------------------------------------------------------------------

static bool paint_all(void) {
	lit_t lit;
	if (!read_time(&lit) || !paint_face()) {
		return false;
	}
	paint_frame(&lit, true);
	return true;
}

static void tick_cb(lv_timer_t *t) {
	(void)t;
	if (lv_tick_elaps(facts_at) >= FACTS_MS) {
		facts_at = lv_tick_get();
		facts_t now;
		read_facts(&now);
		if (memcmp(&now, &shown, sizeof(now)) != 0) {
			shown = now;
			paint_all();
			return;
		}
	}
	lit_t lit;
	if (read_time(&lit)) {
		paint_frame(&lit, false);
	}
}

static void drop_picture(void) {
	if (picture) {
		lv_obj_delete(picture);
		lv_image_cache_drop(frame);
		picture = NULL;
	}
	if (face) {
		lv_draw_buf_destroy(face);
	}
	if (frame) {
		lv_draw_buf_destroy(frame);
	}
	face = frame = NULL;
}

static void close_clock(void) {
	if (!picture) {
		return;
	}
	lv_timer_pause(tick_timer);
	lv_obj_set_hidden(root, true);
	drop_picture();
	// Not when the screen is going dark: the wake sees to the video then.
	if (power_screen_is_on() && !screensaver_is_visible()) {
		videoplayer_ui_resume();
	}
}

static bool open_clock(bool asked) {
	if (picture) {
		return true;
	}
	// A card nobody has answered must not end up behind it.
	if (!root || (!asked && !chargeclock_get_enabled()) || !clock_is_set() || timepage_ring_showing()) {
		return false;
	}
	turned = display_get_rotated();
	face = lv_draw_buf_create((uint32_t)high, (uint32_t)wide, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
	frame = lv_draw_buf_create((uint32_t)high, (uint32_t)wide, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
	if (face && frame) {
		picture = lv_image_create(root);
		lv_image_set_src(picture, frame);
		read_facts(&shown);
		facts_at = lv_tick_get();
		if (paint_all()) {
			videoplayer_ui_suspend(); // a video is drawn over everything LVGL draws
			lv_obj_set_hidden(root, false);
			lv_obj_move_foreground(root);
			lv_timer_resume(tick_timer);
			screensaver_expect(); // see touched_cb()
			return true;
		}
	}
	drop_picture();
	return false;
}

static bool dock_cb(bool show, bool asked) {
	if (show) {
		return open_clock(asked);
	}
	close_clock();
	return false;
}

static void touched_cb(lv_event_t *e) {
	(void)e;
	// As after any other time away from the player: the lock screen first, if
	// there is one. Raised before the clock goes, so no frame shows the page.
	screensaver_prepare();
	power_undock();
}

bool chargeclock_is_visible(void) { return picture != NULL; }
bool chargeclock_get_enabled(void) { return config_get_bool("screen", "charge_clock", true); }
void chargeclock_set_enabled(bool on) {
	config_set_bool("screen", "charge_clock", on);
	config_save();
}

static lv_obj_t *text_label(const lv_font_t *font) {
	lv_obj_t *label = lv_label_create(sheet);
	lv_obj_set_style_text_font(label, font, 0);
	lv_label_set_text(label, "");
	return label;
}

void chargeclock_init(gui_config_t *cfg) {
	wide = (int)cfg->screen_height;
	high = (int)cfg->screen_width;
	unit = (float)high / 240.0f;

	root = lv_obj_create(lv_layer_top());
	lv_obj_remove_style_all(root);
	lv_obj_set_size(root, high, wide);
	lv_obj_set_scrollable(root, false);
	lv_obj_set_clickable(root, true);
	lv_obj_set_hidden(root, true);
	lv_obj_add_event_cb(root, touched_cb, LV_EVENT_CLICKED, NULL);

	stage = lv_obj_create(NULL);
	sheet = lv_obj_create(stage);
	lv_obj_remove_style_all(sheet);
	lv_obj_set_size(sheet, wide, high);
	lv_obj_set_style_bg_color(sheet, COLOR_GROUND, 0);
	lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
	bool small = high < 320;
	const lv_font_t *font = small ? &font_ui_14 : &font_ui_26;
	date_label = text_label(font);
	percent_label = text_label(font);
	alarm_label = text_label(font);
	weather_label = text_label(font);
	half_label = text_label(font);

	tick_timer = lv_timer_create(tick_cb, 500, NULL);
	lv_timer_pause(tick_timer);
	power_set_dock_hook(dock_cb);
}
