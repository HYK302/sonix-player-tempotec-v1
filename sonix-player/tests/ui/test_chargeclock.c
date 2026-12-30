// The charging clock: when it comes up and goes, which way round it lies, that
// the second hand glides and leaves nothing behind, and that the texts keep out
// of each other's way in every language.
//
//     test_chargeclock <language dir> [prefix for .ppm screenshots]
//
// Real: chargeclock.c, alarmclock.c, datetext.c, theme and translations.
// Fake: the clock, the battery, power and the pages.

#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "lvgl/lvgl.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/weather/weather_icon.h"
#include "src/system/device/power.h"

static int64_t fake_ms; // since the epoch
static int fake_clock_gettime(clockid_t id, struct timespec *ts) {
	(void)id;
	ts->tv_sec = (time_t)(fake_ms / 1000);
	ts->tv_nsec = (long)(fake_ms % 1000) * 1000000L;
	return 0;
}
static time_t fake_time(time_t *out) {
	(void)out;
	return (time_t)(fake_ms / 1000);
}
#define clock_gettime fake_clock_gettime
#define time fake_time
#include "src/system/device/alarmclock.c"
#include "src/gui/time/chargeclock.c"
#undef time
#undef clock_gettime

static bool clock_ok = true, h24 = true, rotated, saver_up, ring_up, held;
static int level = 84;
static bool cable_charging = true;
bool clock_is_set(void) { return clock_ok; }
void clock_format_hm(char *out, size_t size, int hour, int minute) {
	if (h24) {
		snprintf(out, size, "%02d:%02d", hour, minute);
	} else {
		snprintf(out, size, "%d:%02d %s", hour % 12 ? hour % 12 : 12, minute, hour < 12 ? "AM" : "PM");
	}
}
bool display_get_rotated(void) { return rotated; }
bool screensaver_is_visible(void) { return saver_up; }
static bool saver_enabled;
void screensaver_expect(void) {}
bool screensaver_prepare(void) {
	assert(chargeclock_is_visible()); // before the clock goes, or the page shows through
	return saver_up = saver_enabled;
}
bool timepage_ring_showing(void) { return ring_up; }
bool power_charging_held(void) { return held; }
void device_state_get(device_state_t *out) {
	memset(out, 0, sizeof(*out));
	if (level >= 0) {
		snprintf(out->battery_percent, sizeof(out->battery_percent), "%d", level);
	}
	out->battery_charging = cable_charging;
}

static bool weather_known = true;
static int degrees = -2;
bool weatherpage_current(int *temperature, const lv_image_dsc_t **mask, bool large) {
	assert(!large);
	*temperature = degrees;
	*mask = &icon_weather_partly_night_small;
	return weather_known;
}

static bool (*dock_hook)(bool, bool);
static bool hook(bool show) { return dock_hook(show, false); }
static bool lit = true;
static int undocks, video_suspends;
void power_set_dock_hook(bool (*cb)(bool, bool)) { dock_hook = cb; }
void power_undock(void) {
	undocks++;
	hook(false);
}
bool power_screen_is_on(void) { return lit; }
void videoplayer_ui_suspend(void) { video_suspends++; }
void videoplayer_ui_resume(void) { video_suspends--; }
void bootlogo_set(int choice, bool dark) { (void)choice; (void)dark; }
bool bootpic_present(void) { return false; }
void fonts_register_change(void (*cb)(void)) { (void)cb; }
int fonts_text_size(void) { return FONTS_TEXT_NORMAL; }

lv_font_t font_ui_14, font_ui_16, font_ui_18, font_ui_20, font_ui_20_bold, font_ui_22, font_ui_22_bold, font_ui_24,
	font_ui_24_bold, font_ui_26, font_ui_28, font_ui_32, font_ui_64_bold;

static uint32_t framebuffer[240 * 320];
static const char *shot_prefix;
static bool finger_down;
static int drawn; // pixels asked to be drawn again

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px) {
	(void)area;
	(void)px;
	lv_display_flush_ready(disp);
}
static void finger_cb(lv_indev_t *indev, lv_indev_data_t *data) {
	(void)indev;
	data->point = (lv_point_t){120, 160};
	data->state = finger_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void invalidated_cb(lv_event_t *e) { drawn += (int)lv_area_get_size(lv_event_get_param(e)); }

static void pass(long ms) {
	for (; ms > 0; ms -= 50) {
		lv_tick_inc(50);
		fake_ms += 50;
		lv_timer_handler();
	}
}

static void shot(const char *name) {
	lv_refr_now(NULL);
	if (!shot_prefix) {
		return;
	}
	char path[512];
	snprintf(path, sizeof(path), "%s%s.ppm", shot_prefix, name);
	FILE *f = fopen(path, "wb");
	assert(f);
	fprintf(f, "P6\n240 320\n255\n");
	for (int i = 0; i < 240 * 320; i++) {
		uint8_t rgb[3] = {(uint8_t)(framebuffer[i] >> 16), (uint8_t)(framebuffer[i] >> 8), (uint8_t)framebuffer[i]};
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

static void set_clock(int month, int day, int hour, int minute, int second) {
	struct tm t = {.tm_year = 126, .tm_mon = month - 1, .tm_mday = day, .tm_hour = hour, .tm_min = minute, .tm_sec = second, .tm_isdst = -1};
	fake_ms = (int64_t)mktime(&t) * 1000;
}

// Which way the second hand points, in degrees from twelve, out of the pixels:
// the middle of everything orange where the dial is bare, inside the numbers,
// and away from the two other hands (at 10:10).
static bool near_hand(float dx, float dy) {
	float a = atan2f(dx, -dy) * 180.0f / (float)M_PI; // -180..180
	return (a > 40 && a < 75) || (a > -75 && a < -35);
}

static float seen_angle(void) {
	double sx = 0, sy = 0, sum = 0;
	for (int y = 0; y < high; y++) {
		for (int x = 0; x < wide; x++) {
			float dx = (float)x - mid_x, dy = (float)y - mid_y, r = hypotf(dx, dy);
			if (r < 0.20f * dial_r || r > 0.45f * dial_r || near_hand(dx, dy)) {
				continue;
			}
			// On the glass, not in the clock's own buffers.
			uint32_t c = framebuffer[(turned ? wide - 1 - x : x) * 240 + (turned ? y : 239 - y)];
			double w = (int)(c >> 16 & 0xff) - (int)(c & 0xff);
			if (w > 24) {
				sx += w * dx / r;
				sy += w * dy / r;
				sum += w;
			}
		}
	}
	assert(sum > 0);
	float a = atan2f((float)sx, (float)-sy) * 180.0f / (float)M_PI;
	return a < 0 ? a + 360 : a;
}

static void check_same_as_new(void) {
	size_t size = (size_t)frame->header.stride * frame->header.h;
	uint8_t *kept = malloc(size);
	assert(kept);
	memcpy(kept, frame->data, size);
	paint_all();
	int different = 0;
	for (size_t i = 0; i < size; i++) {
		different += kept[i] != frame->data[i];
	}
	free(kept);
	assert(different == 0);
}

static void test_coming_and_going(void) {
	// Not while it is switched off, without a clock, or over an unanswered card.
	chargeclock_set_enabled(false);
	assert(!hook(true) && !chargeclock_is_visible());
	assert(dock_hook(true, true) && chargeclock_is_visible()); // asked for, it comes all the same
	hook(false);
	video_suspends = 0;
	chargeclock_set_enabled(true);
	clock_ok = false;
	assert(!hook(true));
	clock_ok = true;
	ring_up = true;
	assert(!hook(true));
	ring_up = false;
	assert(!picture && !face && !frame && video_suspends == 0);

	// A touch goes back, and the page underneath hears nothing of it.
	assert(hook(true) && hook(true) && chargeclock_is_visible() && video_suspends == 1);
	pass(200);
	finger_down = true;
	pass(100);
	assert(chargeclock_is_visible());
	finger_down = false;
	pass(100);
	assert(undocks == 1 && !chargeclock_is_visible() && lv_obj_is_hidden(root) && !face && !frame);
	assert(video_suspends == 0 && lv_timer_get_paused(sweep_timer));
	hook(false); // twice does no harm

	// With a lock screen the touch leads there, and a video waits for that to go.
	saver_enabled = true;
	assert(hook(true));
	pass(200);
	finger_down = true;
	pass(100);
	finger_down = false;
	pass(100);
	assert(undocks == 2 && !chargeclock_is_visible() && saver_up && video_suspends == 1);
	saver_enabled = saver_up = false;
	video_suspends = 0;

	// Closed because the screen goes dark: the video waits for the wake.
	assert(hook(true));
	lit = false;
	hook(false);
	assert(video_suspends == 1);
	lit = true;
	video_suspends = 0;
}

static void test_sweep(void) {
	set_clock(12, 28, 10, 9, 13);
	assert(hook(true));
	pass(1000);
	// Fourteen seconds and on: to the right, where the port is, the lower edge of
	// the panel. Twelve o'clock is on the panel's right.
	for (int turn = 0; turn < 2; turn++) {
		float from = seen_angle();
		assert(fabsf(from - 14.0f * 6.0f) < 1.0f);
		float last = from, least = 9, most = -9;
		drawn = 0;
		for (int i = 0; i < 200; i++) {
			pass(50);
			float now = seen_angle(), step = now - last;
			least = fminf(least, step);
			most = fmaxf(most, step);
			last = now;
		}
		// Ten seconds are sixty degrees, in 200 even steps of 0.3: no ticking.
		printf("sweep: %.1f deg in 200 steps of %.2f..%.2f, %d px each\n", (double)(last - from), (double)least,
			   (double)most, drawn / 200);
		assert(fabsf(last - from - 60.0f) < 1.0f && least > 0.0f && most < 0.7f);
		assert(drawn / 200 < 240 * 320 / 6);
		hook(false);
		rotated = true; // "Rotate screen": the same picture for the eye
		set_clock(12, 28, 10, 9, 13);
		assert(hook(true));
		pass(1000);
	}
	hook(false);
	rotated = false;

	// Twelve is up: at the hour the second hand points to the panel's right.
	set_clock(12, 28, 10, 9, 59);
	assert(hook(true));
	pass(1000);
	assert(seen_angle() < 1.0f || seen_angle() > 359.0f);
	// Drawn piece by piece for an hour's worth of moments, it is what drawing
	// it afresh gives.
	for (int i = 0; i < 40; i++) {
		pass(3000);
		check_same_as_new();
	}
	hook(false);
}

// The hour and minute hands end square: as wide at the very end as before it,
// and gone just past it.
static void test_square_ends(void) {
	set_clock(12, 28, 3, 0, 30); // the minute hand up, the second hand down
	assert(hook(true));
	lv_area_t all = whole();
	hands_t h = {.hour = 0.25f, .minute = 0.0f, .second = 0.5f};
	for (int y = 0; y < high; y++) {
		for (int x = 0; x < wide; x++) {
			*pixel(face, x, y) = lv_color_to_u16(COLOR_GROUND);
		}
	}
	paint_frame(&h, &all);
	int width[3], at[3] = {-6, -2, 2}; // pixels short of the end, and past it
	for (int hand = 0; hand < 2; hand++) {
		for (int i = 0; i < 3; i++) {
			int r = (int)lroundf((hand ? MINUTE_END : HOUR_END) * dial_r) + at[i];
			width[i] = 0;
			for (int d = -8; d <= 8; d++) {
				uint16_t c = hand ? *pixel(frame, (int)mid_x + d, (int)mid_y - r) : *pixel(frame, (int)mid_x + r, (int)mid_y + d);
				width[i] += c != lv_color_to_u16(COLOR_GROUND);
			}
		}
		assert(width[0] >= (hand ? 5 : 7) && width[1] == width[0] && width[2] == 0);
	}
	hook(false);
}

static void test_facts(void) {
	set_clock(12, 28, 10, 9, 0);
	assert(hook(true));
	assert(!strcmp(lv_label_get_text(date_label), "MON, DEC 28"));
	assert(!strcmp(lv_label_get_text(percent_label), "84%"));
	assert(!lv_label_get_text(alarm_label)[0]);
	shot("noalarm");

	// The weather comes, changes and goes while it is up.
	assert(!strcmp(lv_label_get_text(weather_label), "-2°C") && shown.weather_picture);
	degrees = 11;
	pass(1100);
	assert(!strcmp(lv_label_get_text(weather_label), "11°C"));
	weather_known = false;
	pass(1100);
	assert(!lv_label_get_text(weather_label)[0] && !shown.weather_picture);
	shot("noweather");
	weather_known = true;
	degrees = -28;

	// It follows what changes while it is up.
	alarmclock_alarm_t a = {.enabled = true, .hour = 7, .minute = 30};
	alarmclock_add(&a);
	level = 85;
	pass(1100);
	assert(!strcmp(lv_label_get_text(alarm_label), "Alarm 07:30") && !strcmp(lv_label_get_text(percent_label), "85%"));
	level = 100;
	pass(1100);
	assert(!shown.charging);
	shot("full");
	level = 80;
	held = true; // at the charge limit
	pass(1100);
	assert(!shown.charging);
	held = false;
	level = 84;

	// The nearest of them, a snoozed one at its new time, and only within a day.
	int h, m;
	a = (alarmclock_alarm_t){.enabled = true, .hour = 23, .minute = 5, .days = ALARMCLOCK_EVERY_DAY};
	alarmclock_add(&a);
	assert(alarmclock_next_alarm(&h, &m) > 0 && h == 23 && m == 5);
	alarmclock_snooze(10, 0, 5);
	assert(alarmclock_next_alarm(&h, &m) <= 300 && h == 10 && m >= 13 && m <= 15);
	snooze_due_ms = 0;
	alarmclock_timer_start(60); // a timer is not an alarm
	assert(alarmclock_next_alarm(&h, &m) > 3600);
	alarmclock_timer_cancel();
	alarmclock_remove(1);
	a = (alarmclock_alarm_t){.enabled = true, .hour = 7, .minute = 30, .days = 1 << 4}; // Fridays
	alarmclock_set(0, &a);
	assert(alarmclock_next_alarm(&h, &m) > 24 * 3600);
	pass(1100);
	assert(!lv_label_get_text(alarm_label)[0]);

	// Midnight passes under it.
	set_clock(12, 31, 23, 59, 58);
	pass(3000);
	assert(!strcmp(lv_label_get_text(date_label), "FRI, JAN 1"));
	hook(false);
	a = (alarmclock_alarm_t){.enabled = true, .hour = 7, .minute = 30, .days = ALARMCLOCK_EVERY_DAY};
	alarmclock_set(0, &a);
}

static void test_capitals(void) {
	char out[64];
	capitals(out, sizeof(out), "Środa, Październik, łódź");
	assert(!strcmp(out, "ŚRODA, PAŹDZIERNIK, ŁÓDŹ"));
	capitals(out, sizeof(out), "П'ятниця, Неділя, ёж");
	assert(!strcmp(out, "П'ЯТНИЦЯ, НЕДІЛЯ, ЁЖ"));
	capitals(out, sizeof(out), "Mercredi 5 Août, lunedì, März");
	assert(!strcmp(out, "MERCREDI 5 AOÛT, LUNEDÌ, MÄRZ"));
	capitals(out, sizeof(out), "12월 28일 월요일 月曜日");
	assert(!strcmp(out, "12월 28일 월요일 月曜日"));
	capitals(out, 8, "Środa Środa"); // never half a letter
	assert(!strcmp(out, "ŚRODA "));
}

static void test_languages(void) {
	const char *names[16];
	int count = lang_list(names, 16);
	assert(count == 12);
	for (int l = 0; l < count; l++) {
		assert(lang_set(names[l]));
		for (int day = 0; day < 365; day += 17) {
			set_clock(1, 1 + day, 9, 41, 0);
			h24 = day % 2;
			assert(hook(true));
			assert(lv_label_get_text(date_label)[0] && !strchr(lv_label_get_text(date_label), '{'));
			assert(!strstr(lv_label_get_text(date_label), "TIME_"));
			assert(lv_obj_get_x2(date_label) < lv_obj_get_x(percent_label) - 28);
			assert(lv_label_get_text(alarm_label)[0]);
			assert(lv_obj_get_x(alarm_label) >= 0 && lv_obj_get_x2(alarm_label) < lv_obj_get_x(weather_label) - 31);
			assert(lv_obj_get_x2(weather_label) < wide);
			assert(!strcmp(lv_label_get_text(digits), "24")); // numbers in every language
			hook(false);
		}
	}
	h24 = true;
	assert(lang_set("English"));
}

int main(int argc, char **argv) {
	assert(argc > 1);
	shot_prefix = argc > 2 ? argv[2] : NULL;
	char dir[] = "/tmp/sonix-chargeclock-XXXXXX";
	assert(mkdtemp(dir));
	char path[256];
	snprintf(path, sizeof(path), "%s/device_config.ini", dir);
	config_init(path);
	config_set("ui", "language", "English");
	lang_init(argv[1]);
	assert(lang_set("English"));
	set_clock(12, 28, 10, 9, 0);
	alarmclock_init();

	font_ui_14 = lv_font_montserrat_14;
	font_ui_28 = lv_font_montserrat_28;
	lv_init();
	lv_display_t *disp = lv_display_create(240, 320);
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(disp, framebuffer, NULL, sizeof(framebuffer), LV_DISPLAY_RENDER_MODE_DIRECT);
	lv_display_set_flush_cb(disp, flush_cb);
	lv_display_add_event_cb(disp, invalidated_cb, LV_EVENT_INVALIDATE_AREA, NULL);
	lv_indev_t *indev = lv_indev_create();
	lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(indev, finger_cb);
	theme_init();
	theme_set_kind(THEME_KIND_AMBER_ON_BLACK);

	gui_config_t cfg = {.screen_width = 240, .screen_height = 320, .padding = 6, .top_bar_height = 24, .sd_root_path = dir};
	chargeclock_init(&cfg);
	test_capitals();
	test_coming_and_going();
	test_sweep();
	test_square_ends();
	test_facts();
	test_languages();

	static const char *const kinds[THEME_KIND_COUNT] = {"dark", "light", "tokyo", "amber", "oled", "glass"};
	set_clock(12, 28, 10, 9, 36);
	for (int k = 0; k < THEME_KIND_COUNT; k++) {
		theme_set_kind((theme_kind_t)k);
		assert(hook(true));
		shot(kinds[k]);
		hook(false);
	}
	unlink(path);
	rmdir(dir);
	puts("chargeclock: all tests passed");
	return 0;
}
