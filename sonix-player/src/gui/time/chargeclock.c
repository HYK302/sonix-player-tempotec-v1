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
//           of their own that is never shown, photographed on its side; the dial
//           and the two small pictures are drawn here.
//   frame   what is on the glass: the face with the hands over it.
//
// Twenty times a second the box around the second hand is put back from the
// face and drawn again, and only that box goes to the panel. The hands have soft
// edges and positions finer than a pixel, which is what makes the second hand
// glide: its tip moves less than half a pixel at a time.

#define SWEEP_MS 50
#define FACTS_MS 1000 // the texts are looked at this often
#define SLOW_S 5	  // and the hour and minute hands moved this often

// How far the hands reach, in radii of the dial.
#define HOUR_END 0.70f
#define MINUTE_END 0.86f
#define SECOND_END 0.93f
#define SECOND_TAIL -0.20f

#define COLOR_GROUND lv_color_hex(0x111417)

// Everything on it is the theme's accent, brighter or dimmer. In percent.
#define COLOR_HANDS shade(100)
#define COLOR_MARKS shade(85)
#define COLOR_TICKS shade(45)
#define COLOR_DATE shade(75)
#define COLOR_QUIET shade(50)

static lv_obj_t *root;	  // on the top layer, over whatever page is open
static lv_obj_t *picture; // shows `frame`; there only while the clock is
static lv_draw_buf_t *face, *frame;
static lv_timer_t *sweep_timer;

static lv_obj_t *stage; // a screen that is never loaded: the texts, upright
static lv_obj_t *sheet, *date_label, *percent_label, *alarm_label, *weather_label;
static lv_obj_t *digits; // one number of the dial at a time, large; see draw_number()

static int wide, high; // the picture as it is looked at: 320 x 240
static float unit;	   // one pixel of that size
static float mid_x, mid_y, dial_r;
static bool turned; // "Rotate screen" turns the whole panel, so this turns back

typedef struct {
	char date[64], percent[8], alarm[64], weather[16];
	const lv_image_dsc_t *weather_picture; // NULL: nothing to tell
	int level; // of the battery, -1 unknown
	bool charging;
} facts_t;
static facts_t shown;
static uint32_t facts_at;
static int slow_shown;
static lv_area_t second_box;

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

// A point `r` from the middle of the dial, `turns` round from twelve.
static void on_dial(float turns, float r, float *x, float *y) {
	float a = turns * 2.0f * (float)M_PI;
	*x = mid_x + r * sinf(a);
	*y = mid_y - r * cosf(a);
}

// A bar along a radius of the dial, `from` to `to` from the middle, with ends
// cut square.
static void bar(lv_draw_buf_t *buf, const lv_area_t *clip, float turns, float from, float to, float thick, lv_color_t c) {
	float ax, ay, bx, by;
	on_dial(turns, from, &ax, &ay);
	on_dial(turns, to, &bx, &by);
	lv_area_t box = box_of(ax, ay, bx, by, thick / 2 + 1);
	if (!cut(&box, clip)) {
		return;
	}
	float ux = (bx - ax) / (to - from), uy = (by - ay) / (to - from);
	for (int y = box.y1; y <= box.y2; y++) {
		for (int x = box.x1; x <= box.x2; x++) {
			float ex = (float)x - ax, ey = (float)y - ay;
			float along = ex * ux + ey * uy, across = fabsf(ex * uy - ey * ux);
			float ends = LV_MIN(along, to - from - along) + 0.5f, sides = thick / 2 + 0.5f - across;
			if (ends > 0 && sides > 0) {
				// No side can cover more of a pixel than the bar is wide.
				blend(pixel(buf, x, y), c, LV_MIN(ends, 1.0f) * LV_MIN(LV_MIN(sides, 1.0f), thick));
			}
		}
	}
}

// ---------------------------------------------------------------------------
// The hands
// ---------------------------------------------------------------------------

typedef struct {
	float hour, minute, second; // turns from twelve
	int slow;					// changes when the first two are due to move
} hands_t;

static bool read_hands(hands_t *h) {
	struct timespec ts;
	struct tm t;
	if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
		return false;
	}
	time_t now = ts.tv_sec;
	if (!localtime_r(&now, &t)) {
		return false;
	}
	h->second = ((float)t.tm_sec + (float)ts.tv_nsec / 1e9f) / 60.0f;
	h->slow = ((t.tm_hour * 60 + t.tm_min) * 60 + t.tm_sec) / SLOW_S;
	float minutes = (float)t.tm_min + (float)(t.tm_sec / SLOW_S * SLOW_S) / 60.0f;
	h->minute = minutes / 60.0f;
	h->hour = ((float)(t.tm_hour % 12) + minutes / 60.0f) / 12.0f;
	return true;
}

static void second_ends(const hands_t *h, float *ax, float *ay, float *bx, float *by) {
	on_dial(h->second, SECOND_TAIL * dial_r, ax, ay);
	on_dial(h->second, SECOND_END * dial_r, bx, by);
}

static lv_area_t box_of_second(const hands_t *h) {
	float ax, ay, bx, by;
	second_ends(h, &ax, &ay, &bx, &by);
	return box_of(ax, ay, bx, by, 2 * unit + 1);
}

// An outline as far as `solid`, filled from there to the end.
static void draw_hand(const lv_area_t *box, float turns, float solid, float end, float thick) {
	bar(frame, box, turns, 0, end * dial_r, thick, COLOR_HANDS);
	bar(frame, box, turns, 0, solid * dial_r, thick - 2.2f * unit, COLOR_GROUND);
}

static void paint_frame(const hands_t *h, const lv_area_t *box) {
	for (int y = box->y1; y <= box->y2; y++) {
		for (int x = box->x1; x <= box->x2; x++) {
			*pixel(frame, x, y) = *pixel(face, x, y);
		}
	}
	draw_hand(box, h->hour, 0.29f, HOUR_END, 7.0f * unit);
	draw_hand(box, h->minute, 0.24f, MINUTE_END, 5.0f * unit);
	line(frame, box, mid_x, mid_y, mid_x, mid_y, 11.0f * unit, COLOR_GROUND);
	ring(frame, box, mid_x, mid_y, 5.5f * unit, 1.2f * unit, COLOR_HANDS);
	bar(frame, box, h->second, SECOND_TAIL * dial_r, SECOND_END * dial_r, 1.4f * unit, COLOR_HANDS);
	line(frame, box, mid_x, mid_y, mid_x, mid_y, 4.6f * unit, COLOR_HANDS);

	lv_area_t on_panel = turned ? (lv_area_t){box->y1, wide - 1 - box->x2, box->y2, wide - 1 - box->x1}
								: (lv_area_t){high - 1 - box->y2, box->x1, high - 1 - box->y1, box->x2};
	lv_obj_invalidate_area(picture, &on_panel);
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
	struct tm now;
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
					 y + bolt[i + 1][1] * unit, (pass ? 1.5f : 3.8f) * unit, pass ? COLOR_HANDS : COLOR_GROUND);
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

// A number `size` high with its middle at (cx, cy), `turns` round. There is no
// font small enough and none that leans, so a large one is photographed and
// brought down to size, sixteen samples to a pixel.
static void draw_number(int number, float cx, float cy, float turns, float size, lv_color_t c) {
	lv_label_set_text_fmt(digits, "%d", number);
	lv_draw_buf_t *photo = lv_snapshot_take(digits, LV_COLOR_FORMAT_RGB565);
	if (!photo) {
		return;
	}
	int w = (int)photo->header.w, h = (int)photo->header.h;
	const uint16_t *ink = (const uint16_t *)(const void *)photo->data;
	int stride = (int)photo->header.stride / 2;
	int x1 = w, y1 = h, x2 = -1, y2 = -1; // where the ink is: a line has room above and below
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			if ((ink[y * stride + x] >> 5 & 0x3f) > 0x1f) {
				x1 = LV_MIN(x1, x);
				x2 = LV_MAX(x2, x);
				y1 = LV_MIN(y1, y);
				y2 = LV_MAX(y2, y);
			}
		}
	}
	if (x2 >= 0) {
		float scale = (float)(y2 - y1 + 1) / size;
		float ox = (float)(x1 + x2) / 2, oy = (float)(y1 + y2) / 2;
		float co = cosf(turns * 2.0f * (float)M_PI) * scale, si = sinf(turns * 2.0f * (float)M_PI) * scale;
		lv_area_t box = box_of(cx, cy, cx, cy, hypotf((float)w, (float)h) / 2 / scale + 1);
		for (int y = box.y1; y <= box.y2; y++) {
			for (int x = box.x1; x <= box.x2; x++) {
				int sum = 0;
				for (int i = 0; i < 16; i++) {
					float dx = (float)x - cx + (float)(i % 4) / 4 - 0.375f;
					float dy = (float)y - cy + (float)(i / 4) / 4 - 0.375f;
					int sx = (int)lroundf(ox + dx * co + dy * si), sy = (int)lroundf(oy - dx * si + dy * co);
					if (sx >= 0 && sx < w && sy >= 0 && sy < h) {
						sum += ink[sy * stride + sx] >> 5 & 0x3f;
					}
				}
				if (sum) {
					blend(pixel(face, x, y), c, (float)sum / (16 * 63));
				}
			}
		}
	}
	lv_draw_buf_destroy(photo);
}

// After a wall clock of the seventies: 1 to 12 upright inside a thin circle, and
// around it 13 to 24, leaning with the dial, each at a dot (two at the top).
static void draw_dial(const lv_area_t *all) {
	ring(face, all, mid_x, mid_y, dial_r, 1.0f * unit, COLOR_MARKS);
	ring(face, all, mid_x, mid_y, dial_r - 2.6f * unit, 1.0f * unit, COLOR_TICKS);
	ring(face, all, mid_x, mid_y, 0.725f * dial_r, 1.0f * unit, COLOR_TICKS);
	for (int i = 0; i < 60; i++) {
		float turns = (float)i / 60.0f;
		bool hour = i % 5 == 0;
		bar(face, all, turns, (hour ? 0.895f : 0.91f) * dial_r, 0.95f * dial_r, 1.0f * unit, hour ? COLOR_MARKS : COLOR_TICKS);
		bar(face, all, turns, 0.64f * dial_r, 0.70f * dial_r, (hour ? 2.4f : 1.0f) * unit, hour ? COLOR_MARKS : COLOR_TICKS);
	}
	for (int i = 1; i <= 12; i++) {
		float x, y, turns = (float)i / 12.0f;
		on_dial(turns, 0.535f * dial_r, &x, &y);
		draw_number(i, x, y, 0, 11.0f * unit, COLOR_MARKS);
		// The lower ones stand on their heads, to be read from below.
		on_dial(turns, 0.835f * dial_r, &x, &y);
		draw_number(i + 12, x, y, i > 3 && i < 9 ? turns + 0.5f : turns, 7.0f * unit, COLOR_MARKS);
		for (int dot = 0; dot < (i == 12 ? 2 : 1); dot++) {
			on_dial(turns + (i == 12 ? (float)dot * 0.012f - 0.006f : 0), 0.762f * dial_r, &x, &y);
			line(face, all, x, y, x, y, 3.0f * unit, COLOR_MARKS);
		}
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
	lv_obj_set_style_text_color(date_label, COLOR_DATE, 0);
	lv_obj_set_style_text_color(percent_label, COLOR_DATE, 0);
	lv_obj_set_style_text_color(alarm_label, COLOR_DATE, 0);
	lv_obj_set_style_text_color(weather_label, COLOR_DATE, 0);
	lv_obj_align(percent_label, LV_ALIGN_TOP_RIGHT, -edge, top);
	lv_obj_align(date_label, LV_ALIGN_TOP_LEFT, edge, top);
	lv_obj_align(alarm_label, LV_ALIGN_BOTTOM_LEFT, edge + (int)(19 * unit), -top);
	lv_obj_align(weather_label, LV_ALIGN_BOTTOM_RIGHT, -edge, -top);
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
	draw_dial(&all);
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
	hands_t h;
	if (!read_hands(&h) || !paint_face()) {
		return false;
	}
	lv_area_t all = whole();
	paint_frame(&h, &all);
	second_box = box_of_second(&h);
	slow_shown = h.slow;
	return true;
}

static void sweep_cb(lv_timer_t *t) {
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
	hands_t h;
	if (!read_hands(&h)) {
		return;
	}
	lv_area_t next = box_of_second(&h), box = second_box;
	if (h.slow != slow_shown) {
		slow_shown = h.slow;
		box = box_of(mid_x, mid_y, mid_x, mid_y, MINUTE_END * dial_r + 4 * unit);
	}
	// Where the hand was as well as where it is going. They all but coincide,
	// so one box around both costs next to nothing.
	box = (lv_area_t){LV_MIN(box.x1, LV_MIN(next.x1, second_box.x1)), LV_MIN(box.y1, LV_MIN(next.y1, second_box.y1)),
					  LV_MAX(box.x2, LV_MAX(next.x2, second_box.x2)), LV_MAX(box.y2, LV_MAX(next.y2, second_box.y2))};
	second_box = next;
	paint_frame(&h, &box);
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
	lv_timer_pause(sweep_timer);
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
			lv_timer_resume(sweep_timer);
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
	mid_x = (float)(wide - 1) / 2;
	mid_y = (float)(high - 1) / 2 + unit;
	dial_r = 96 * unit;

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
	digits = lv_label_create(stage);
	lv_obj_set_style_text_font(digits, &font_ui_28, 0);
	lv_obj_set_style_text_color(digits, lv_color_white(), 0);

	sweep_timer = lv_timer_create(sweep_cb, SWEEP_MS, NULL);
	lv_timer_pause(sweep_timer);
	power_set_dock_hook(dock_cb);
}
