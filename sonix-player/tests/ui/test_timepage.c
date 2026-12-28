// The Time pages, pressed as a finger would: the timer's wheels and buttons, an
// alarm made, edited, switched and deleted, and the card that comes up when one
// rings (over the screensaver, with the screen off, unanswered, from the keys).
//
//     test_timepage <language dir> [prefix for .ppm screenshots]
//
// Real: timepage.c, alarmclock.c, the grid, rows, theme, icons and translations.
// Fake: the clock, the sound, power and page navigation.

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "lvgl/lvgl.h"
#include "src/gui/board_profile.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/coverflow.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/time/timepage.h"
#include "src/gui/video/videoplayer_ui.h"
#include "src/system/audio/alarmsound.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"

static int64_t fake_ms = 1000000;
static time_t fake_epoch;
static int fake_clock_gettime(clockid_t id, struct timespec *ts) {
	(void)id;
	ts->tv_sec = (time_t)(fake_ms / 1000);
	ts->tv_nsec = (long)(fake_ms % 1000) * 1000000L;
	return 0;
}
static time_t fake_time(time_t *out) {
	(void)out;
	return fake_epoch + (time_t)(fake_ms / 1000);
}
#define clock_gettime fake_clock_gettime
#define time fake_time
#include "src/system/device/alarmclock.c"
#undef time
#undef clock_gettime

static bool h24 = true, clock_ok = true;
bool clock_is_set(void) { return clock_ok; }
bool clock_use_24h(void) { return h24; }
void clock_format_hm(char *out, size_t size, int hour, int minute) {
	if (h24) {
		snprintf(out, size, "%02d:%02d", hour, minute);
	} else {
		snprintf(out, size, "%d:%02d %s", hour % 12 ? hour % 12 : 12, minute, hour < 12 ? "AM" : "PM");
	}
}

static bool sounding, interrupted;
static int sounds;
void alarmsound_start(void) {
	assert(!sounding);
	sounding = true;
	sounds++;
}
void alarmsound_stop(void) { sounding = false; }
bool alarmsound_interrupted(void) { return interrupted; }

static bool screen_on = true;
static lv_obj_t *saver;
static bool (*button_hook)(void);
void power_screen_on(void) {
	if (!screen_on) {
		screen_on = true;
		lv_obj_set_hidden(saver, false);
		lv_obj_move_foreground(saver);
	}
}
void power_notify_activity(void) {}
void power_pause_in_standby(lv_timer_t *timer) { (void)timer; }
void power_set_button_hook(bool (*cb)(void)) { button_hook = cb; }
static bool dimmed = true, clock_up;
void power_dock_dim(bool on) { dimmed = on; }
bool chargeclock_is_visible(void) { return clock_up; }
static int video_suspends;
void videoplayer_ui_suspend(void) { video_suspends++; }
void videoplayer_ui_resume(void) { video_suspends--; }

void switch_screen(lv_obj_t *screen) { lv_screen_load(screen); }
void switch_screen_return_to(lv_obj_t *screen) { lv_screen_load(screen); }
void switch_screen_cb(lv_event_t *e) { switch_screen(lv_event_get_user_data(e)); }
void switcher_attach_back_gesture(lv_obj_t *obj) { (void)obj; }
void switcher_mark_fresh_start(lv_obj_t *obj) { (void)obj; }
bool switcher_back_drag_active(void) { return false; }
void player_sheet_attach_drag(lv_obj_t *obj, bool opening) { (void)obj; (void)opening; }
bool player_sheet_drag_active(void) { return false; }
void coverflow_attach_edge(lv_obj_t *obj, gui_config_t *cfg) { (void)obj; (void)cfg; }
bool coverflow_drag_active(void) { return false; }
bool coverflow_is_open(void) { return false; }
void bootlogo_set(int choice, bool dark) { (void)choice; (void)dark; }
bool bootpic_present(void) { return false; }
void gui_notify_popup(const char *text) {
	(void)text;
	assert(!"unexpected popup");
}
void fonts_register_change(void (*cb)(void)) { (void)cb; }
int fonts_text_size(void) { return FONTS_TEXT_NORMAL; }

lv_font_t font_ui_14, font_ui_16, font_ui_18, font_ui_20, font_ui_20_bold, font_ui_22, font_ui_22_bold, font_ui_24,
	font_ui_24_bold, font_ui_26, font_ui_28, font_ui_32, font_ui_64_bold;

static void init_fonts(void) {
	lv_font_t *small[] = {&font_ui_14, &font_ui_16, &font_ui_18, &font_ui_20, &font_ui_20_bold};
	lv_font_t *body[] = {&font_ui_22, &font_ui_22_bold, &font_ui_24, &font_ui_24_bold, &font_ui_26};
	for (size_t i = 0; i < 5; i++) {
		*small[i] = lv_font_montserrat_14;
		*body[i] = lv_font_montserrat_16;
	}
	font_ui_28 = font_ui_32 = lv_font_montserrat_20;
	font_ui_64_bold = lv_font_montserrat_36;
}

// ---- Helpers --------------------------------------------------------------

static uint32_t framebuffer[240 * 320];
static const char *shot_prefix;
static int finger_x, finger_y;
static bool finger_down;

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px) {
	(void)area;
	(void)px;
	lv_display_flush_ready(disp);
}
static void finger_cb(lv_indev_t *indev, lv_indev_data_t *data) {
	(void)indev;
	data->point.x = finger_x;
	data->point.y = finger_y;
	data->state = finger_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void pass(long ms) {
	for (; ms > 0; ms -= 50) {
		lv_tick_inc(50);
		fake_ms += 50;
		lv_timer_handler();
	}
}

static void shot(const char *name) {
	pass(100);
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

static bool visible(lv_obj_t *obj) {
	for (; obj; obj = lv_obj_get_parent(obj)) {
		if (lv_obj_is_hidden(obj)) {
			return false;
		}
	}
	return true;
}

static lv_obj_t *find_text(lv_obj_t *root, const char *text, int *skip) {
	if (lv_obj_check_type(root, &lv_label_class) && !strcmp(lv_label_get_text(root), text) && visible(root) && (*skip)-- == 0) {
		return root;
	}
	for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++) {
		lv_obj_t *found = find_text(lv_obj_get_child(root, (int32_t)i), text, skip);
		if (found) {
			return found;
		}
	}
	return NULL;
}
static lv_obj_t *seen(const char *text) {
	int skip = 0;
	lv_obj_t *found = find_text(lv_layer_top(), text, &skip);
	return found ? found : find_text(lv_screen_active(), text, &skip);
}

// Presses the middle of what shows, scrolled into view the way a hand would.
static void tap(lv_obj_t *obj) {
	assert(obj);
	lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);
	lv_obj_update_layout(obj);
	lv_area_t a;
	lv_obj_get_coords(obj, &a);
	finger_x = (a.x1 + a.x2) / 2;
	finger_y = (a.y1 + a.y2) / 2;
	assert(finger_x >= 0 && finger_x < 240 && finger_y >= 0 && finger_y < 320);
	finger_down = true;
	pass(100);
	finger_down = false;
	pass(100);
}

// The nth roller of the page on screen that shows.
static lv_obj_t *roller(lv_obj_t *root, int *n) {
	if (lv_obj_check_type(root, &lv_roller_class) && visible(root) && (*n)-- == 0) {
		return root;
	}
	for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++) {
		lv_obj_t *found = roller(lv_obj_get_child(root, (int32_t)i), n);
		if (found) {
			return found;
		}
	}
	return NULL;
}
static lv_obj_t *wheel(int n) { return roller(lv_screen_active(), &n); }
static void turn(int n, int value) {
	assert(wheel(n));
	lv_roller_set_selected(wheel(n), (uint32_t)value, LV_ANIM_OFF);
}

// Nothing on the page may reach past the panel's edges sideways.
static void check_width(lv_obj_t *obj) {
	if (lv_obj_is_hidden(obj)) {
		return;
	}
	lv_area_t a;
	lv_obj_get_coords(obj, &a);
	if (a.x1 < 0 || a.x2 >= 240) {
		fprintf(stderr, "%s: %d..%d \"%s\"\n", lang_current(), (int)a.x1, (int)a.x2,
				lv_obj_check_type(obj, &lv_label_class) ? lv_label_get_text(obj) : "(not a label)");
		assert(!"past the edge");
	}
	if (lv_obj_check_type(obj, &lv_roller_class) || lv_obj_check_type(obj, &lv_switch_class)) {
		return;
	}
	for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
		check_width(lv_obj_get_child(obj, (int32_t)i));
	}
}
static void check_page(void) {
	lv_obj_update_layout(lv_screen_active());
	check_width(lv_screen_active());
}

// ---------------------------------------------------------------------------

static void test_timer(void) {
	switch_screen(time_screen);
	check_page();
	shot("time");
	tap(seen(tr("timer")));
	assert(lv_screen_active() == timer_screen);
	assert(lv_roller_get_selected(wheel(1)) == 5); // five minutes, to begin with
	assert(!seen(tr("cancel")));
	check_page();
	shot("timer");
	turn(1, 1);
	turn(2, 30);
	tap(seen(tr("time_start")));
	assert(alarmclock_timer_state() == ALARMCLOCK_TIMER_RUNNING && !wheel(0));
	pass(10000);
	assert(seen("01:20") || seen("01:21"));
	check_page();
	shot("timer-running");
	tap(seen(tr("time_pause")));
	uint32_t left = alarmclock_timer_left();
	pass(5000);
	assert(alarmclock_timer_left() == left);
	tap(seen(tr("time_resume")));
	tap(seen(tr("cancel")));
	assert(alarmclock_timer_state() == ALARMCLOCK_TIMER_IDLE && wheel(0));

	alarmclock_timer_start(2 * 3600);
	pass(300);
	check_page(); // the hours too
	alarmclock_timer_cancel();

	// It rings from any page, over a video, and says so.
	switch_screen(time_screen);
	alarmclock_timer_start(3);
	pass(2500);
	assert(!sounding && !seen(tr("time_is_up")));
	pass(1500);
	assert(sounding && seen(tr("time_is_up")) && !seen(tr("time_snooze")) && video_suspends == 1);
	shot("ring-timer");
	tap(seen(tr("time_dismiss")));
	assert(!sounding && !seen(tr("time_is_up")) && !alarmclock_pending() && video_suspends == 0);
}

static void test_alarms(void) {
	tap(seen(tr("alarm")));
	assert(lv_screen_active() == alarms_screen && seen(tr("time_alarm_note")));
	struct tm now;
	char today[64];
	assert(alarmclock_now(&now) && now.tm_mon == 2 && now.tm_mday == 4);
	snprintf(today, sizeof(today), "Wed, Mar 4 · %02d:%02d", now.tm_hour, now.tm_min);
	assert(seen(today));
	pass(61000); // it moves on while the page is open
	assert(!seen(today));
	shot("alarms-none");
	tap(seen(tr("time_add_alarm")));
	assert(lv_screen_active() == alarmedit_screen && lv_roller_get_selected(wheel(0)) == 7);
	assert(!wheel(2) && !seen(tr("delete")) && seen(tr("time_once")));
	turn(0, 6);
	turn(1, 45);
	for (int i = 0; i < 5; i++) {
		static const char *const days[] = {"time_mon", "time_tue", "time_wed", "time_thu", "time_fri"};
		tap(seen(tr(days[i])));
	}
	assert(seen(tr("time_weekdays")));
	check_page();
	lv_obj_scroll_to_view_recursive(wheel(0), LV_ANIM_OFF);
	shot("alarm-edit");
	tap(seen(tr("time_save")));
	alarmclock_alarm_t a;
	assert(lv_screen_active() == alarms_screen && alarmclock_count() == 1 && alarmclock_get(0, &a));
	assert(a.enabled && a.hour == 6 && a.minute == 45 && a.days == 0x1f && seen("06:45"));

	// The switch is the switch, the rest of the row opens it.
	lv_obj_t *row = lv_obj_get_parent(lv_obj_get_parent(seen("06:45")));
	tap(lv_obj_get_child(row, 1));
	assert(lv_screen_active() == alarms_screen && alarmclock_get(0, &a) && !a.enabled && !alarmclock_pending());
	tap(seen("06:45"));
	assert(lv_screen_active() == alarmedit_screen && lv_roller_get_selected(wheel(1)) == 45);

	// Twelve hours: noon and midnight are the ones that go wrong.
	h24 = false;
	switch_screen(alarms_screen);
	tap(seen("6:45 AM"));
	assert(wheel(2) && lv_roller_get_selected(wheel(0)) == 6 && lv_roller_get_selected(wheel(2)) == 0);
	check_page();
	shot("alarm-edit-12h");
	turn(0, 0);
	tap(seen(tr("time_save")));
	assert(alarmclock_get(0, &a) && a.hour == 0 && a.enabled);
	tap(seen("12:45 AM"));
	turn(2, 1);
	tap(seen(tr("time_save")));
	assert(alarmclock_get(0, &a) && a.hour == 12 && seen("12:45 PM"));
	h24 = true;

	// Five, the longest text of days among them, and no more offered.
	a = (alarmclock_alarm_t){.enabled = true, .hour = 7, .minute = 30, .days = 0x3f};
	for (int i = 1; i < ALARMCLOCK_MAX; i++) {
		alarmclock_add(&a);
	}
	switch_screen(time_screen);
	switch_screen(alarms_screen);
	assert(!seen(tr("time_add_alarm")));
	check_page();
	shot("alarms-full");
	while (alarmclock_count() > 1) {
		tap(seen("07:30"));
		tap(seen(tr("delete")));
	}
	assert(seen(tr("time_add_alarm")) && alarmclock_get(0, &a) && a.hour == 12);
	alarmclock_remove(0);

	clock_ok = false;
	switch_screen(time_screen);
	switch_screen(alarms_screen);
	assert(seen(tr("time_clock_not_set")) && lv_obj_is_hidden(lv_obj_get_child(lv_obj_get_parent(seen(tr("time_clock_not_set"))), 0)));
	clock_ok = true;
	switch_screen(time_screen);
}

// An alarm set for the coming minute, and the time let run to it.
static void ring_now(void) {
	time_t next = (fake_time(NULL) / 60 + 1) * 60;
	struct tm t;
	localtime_r(&next, &t);
	alarmclock_alarm_t a = {.enabled = true, .hour = t.tm_hour, .minute = t.tm_min};
	int before = sounds;
	alarmclock_add(&a);
	pass(61000);
	assert(sounding && sounds == before + 1);
}

static void test_ringing(void) {
	// With the screen off: it comes on, and the card is over the screensaver.
	screen_on = false;
	ring_now();
	assert(screen_on);
	lv_obj_t *card = seen(tr("time_snooze"));
	assert(card && lv_obj_get_index(saver) < lv_obj_get_index(lv_obj_get_parent(lv_obj_get_parent(lv_obj_get_parent(card)))));
	shot("ring-alarm");
	lv_obj_set_hidden(saver, true);
	tap(seen(tr("time_snooze")));
	assert(!sounding && !seen(tr("time_snooze")) && alarmclock_seconds_until_next() > 290);
	pass(295000);
	assert(!sounding);
	pass(6000);
	assert(sounding);

	// The power button while it rings is a snooze, and only then.
	assert(button_hook());
	assert(!sounding && alarmclock_pending() && !button_hook());
	pass(301000);
	assert(sounding);
	tap(seen(tr("time_dismiss")));
	assert(!sounding && !alarmclock_pending());
	alarmclock_remove(0);

	// Nobody there: the sound gives up, the card stays to be found.
	ring_now();
	pass(61000);
	assert(!sounding && seen(tr("time_dismiss")) && !button_hook());
	tap(seen(tr("time_dismiss")));
	assert(!seen(tr("time_dismiss")));
	alarmclock_remove(0);

	// Over the charging clock: bright while it rings, dim again after, and a
	// video under the clock stays put until the clock goes.
	clock_up = true;
	ring_now();
	assert(!dimmed && timepage_ring_showing() && video_suspends == 1);
	pass(61000);
	assert(dimmed && timepage_ring_showing());
	tap(seen(tr("time_dismiss")));
	assert(dimmed && !timepage_ring_showing() && video_suspends == 1);
	video_suspends = 0;
	clock_up = false;
	alarmclock_remove(0);

	// Play pressed on the remote answers it too.
	ring_now();
	interrupted = true;
	pass(600);
	assert(!sounding && !seen(tr("time_dismiss")));
	interrupted = false;
	alarmclock_remove(0);
	assert(video_suspends == 0);
}

int main(int argc, char **argv) {
	assert(argc > 1);
	shot_prefix = argc > 2 ? argv[2] : NULL;
	char dir[] = "/tmp/sonix-timepage-XXXXXX";
	assert(mkdtemp(dir));
	char path[256];
	snprintf(path, sizeof(path), "%s/device_config.ini", dir);
	config_init(path);
	config_set("ui", "language", "English");
	lang_init(argv[1]);
	assert(lang_set("English"));

	struct tm start = {.tm_year = 126, .tm_mon = 2, .tm_mday = 4, .tm_hour = 9, .tm_isdst = -1};
	fake_epoch = mktime(&start) - (time_t)(fake_ms / 1000);
	alarmclock_init();

	init_fonts();
	lv_init();
	lv_display_t *disp = lv_display_create(240, 320);
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(disp, framebuffer, NULL, sizeof(framebuffer), LV_DISPLAY_RENDER_MODE_DIRECT);
	lv_display_set_flush_cb(disp, flush_cb);
	lv_indev_t *indev = lv_indev_create();
	lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(indev, finger_cb);
	theme_init();
	theme_set_kind(THEME_KIND_LIGHT);

	gui_config_t cfg = {.screen_width = 240, .screen_height = 320, .padding = 6, .top_bar_height = 24, .sd_root_path = dir};
	time_screen = lv_obj_create(NULL);
	timer_screen = lv_obj_create(NULL);
	alarms_screen = lv_obj_create(NULL);
	alarmedit_screen = lv_obj_create(NULL);
	saver = lv_obj_create(lv_layer_top());
	lv_obj_set_size(saver, 240, 320);
	lv_obj_set_hidden(saver, true);
	timepage_init(&cfg);
	timepage_ring_init(&cfg);

	test_timer();
	test_alarms();
	test_ringing();

	// Every theme's repaint, and the words of every language inside the panel.
	for (int kind = THEME_KIND_DARK; kind < THEME_KIND_CUSTOM; kind++) {
		theme_set_kind((theme_kind_t)kind);
		switch_screen(time_screen);
		pass(100);
		switch_screen(timer_screen);
		pass(100);
	}
	theme_set_kind(THEME_KIND_LIGHT);
	const char *names[16];
	int languages = lang_list(names, 16);
	assert(languages == 12);
	alarmclock_add(&(alarmclock_alarm_t){.hour = 7, .minute = 30, .days = 0x3f});
	for (int i = 0; i < languages; i++) {
		char name[64];
		snprintf(name, sizeof(name), "%s", names[i]);
		assert(lang_set(name));
		lv_obj_t *const pages[] = {time_screen, timer_screen, alarms_screen};
		for (int p = 0; p < 3; p++) {
			switch_screen(pages[p]);
			check_page();
		}
		tap(seen("07:30"));
		assert(lv_screen_active() == alarmedit_screen);
		assert(seen(tr("delete")) && seen(tr("time_save")) && seen(tr("time_sun")));
		check_page();

		ring_now();
		assert(seen(tr("time_snooze")));
		check_width(lv_layer_top());
		tap(seen(tr("time_dismiss")));
		alarmclock_remove(1);
		assert(lang_list(names, 16) == languages);
	}

	lv_deinit();
	unlink(path);
	rmdir(dir);
	printf("PASS time pages\n");
	return 0;
}
