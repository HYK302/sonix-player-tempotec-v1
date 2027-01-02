/* Issue #267: 100% must survive screen-off/wake without driving full-duty PWM.
 * Real: power/charging-screen brightness selection, fades and wake sequences,
 * and LVGL. Fake: sysfs, time, audio/radios and scheduling the power tick. No
 * device nodes are opened, no service is started, and no real sleeps occur.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "lvgl/lvgl.h"
#include "src/system/device/backlight.h"

lv_font_t font_ui_14;

#define TEST_BRIGHTNESS "/test/backlight/brightness"
#define TEST_MAX "/test/backlight/max_brightness"
#define TEST_BLANK "/test/fb/blank"

enum { BRIGHTNESS, MAX_BRIGHTNESS, BLANK, NODE_COUNT };
static struct {
	long value;
	bool available;
} nodes[NODE_COUNT];
static struct {
	int node;
	long value;
} writes[4096];
static size_t write_count;

/* A sysfs-like stream: reads return the attribute's value, writes commit on
 * close. Record every write, not just the last one, to catch transient max
 * writes in init, fades, blank/unblank and the guarded wake window.
 */
typedef struct {
	int node;
	bool writing;
	char text[64];
	size_t length, offset;
} node_file_t;

static ssize_t node_read(void *cookie, char *buf, size_t size) {
	node_file_t *file = cookie;
	size_t left = file->length - file->offset;
	if (size > left) size = left;
	memcpy(buf, file->text + file->offset, size);
	file->offset += size;
	return (ssize_t)size;
}

static ssize_t node_write(void *cookie, const char *buf, size_t size) {
	node_file_t *file = cookie;
	assert(file->length + size < sizeof(file->text));
	memcpy(file->text + file->length, buf, size);
	file->length += size;
	file->text[file->length] = '\0';
	return (ssize_t)size;
}

static int node_close(void *cookie) {
	node_file_t *file = cookie;
	if (file->writing) {
		char *end;
		long value = strtol(file->text, &end, 10);
		assert(end != file->text && *end == '\0');
		assert(write_count < sizeof(writes) / sizeof(writes[0]));
		writes[write_count].node = file->node;
		writes[write_count++].value = value;
		nodes[file->node].value = value;
	}
	free(file);
	return 0;
}

static FILE *display_fopen(const char *path, const char *mode) {
	int node = -1;
	if (!strcmp(path, TEST_BRIGHTNESS) || !strcmp(path, "/sys/class/backlight/backlight_pwm0/brightness"))
		node = BRIGHTNESS;
	if (!strcmp(path, TEST_MAX) || !strcmp(path, "/sys/class/backlight/backlight_pwm0/max_brightness"))
		node = MAX_BRIGHTNESS;
	if (!strcmp(path, TEST_BLANK) || !strcmp(path, "/sys/class/graphics/fb0/blank"))
		node = BLANK;
	if (node < 0 || !nodes[node].available) {
		errno = ENOENT;
		return NULL; // Never fall through to the host's real sysfs.
	}
	node_file_t *file = calloc(1, sizeof(*file));
	assert(file);
	file->node = node;
	file->writing = mode[0] == 'w';
	if (!file->writing)
		file->length = (size_t)snprintf(file->text, sizeof(file->text), "%ld\n", nodes[node].value);
	cookie_io_functions_t io = {.read = node_read, .write = node_write, .close = node_close};
	FILE *stream = fopencookie(file, mode, io);
	assert(stream);
	return stream;
}

static uint32_t test_ms = 1000;
static int display_clock_gettime(clockid_t clock, struct timespec *ts) {
	(void)clock;
	ts->tv_sec = test_ms / 1000;
	ts->tv_nsec = (test_ms % 1000) * 1000000L;
	return 0;
}
static uint32_t key_due; // the button thread: a press while the UI is busy with a wake
void power_notify_power_key(void);
static uint32_t leak_due, leak_ms; // the driver lighting the panel by itself, and for how long it stayed lit
static int display_usleep(useconds_t us) {
	test_ms += (us + 999) / 1000;
	if (leak_due && nodes[BRIGHTNESS].value > 0) leak_ms += (us + 999) / 1000;
	if (leak_due && test_ms >= leak_due) {
		nodes[BRIGHTNESS].value = 60;
		leak_due = test_ms + 40;
	}
	if (key_due && test_ms >= key_due) {
		key_due = 0;
		power_notify_power_key();
	}
	assert(test_ms < 120000); // Also catch a fade stuck at an unreachable max.
	return 0;
}
static uint32_t display_tick(void) { return test_ms; }

/* Only explicit transitions run in this fixture. Discard the power timer's
 * callback without retaining the unrelated shutdown/suspend/network graph.
 * sizeof still references it, so the production file compiles warning-clean.
 */
#define lv_timer_create(cb, period, data) ((void)sizeof(&(cb)), lv_timer_create(NULL, period, data))
#define fopen display_fopen
#define clock_gettime display_clock_gettime
#define usleep display_usleep
#include "src/system/device/power.c"
#undef lv_timer_create
#include "src/gui/shell/chargescreen.c"
#undef fopen
#undef clock_gettime
#undef usleep

static long saved_brightness = -1;
static long wake_hold;
static bool bt_tx, bt_rx, credible_vsync;
static bool waveform_lit, led_dark;
static bool saver_visible;
static tape_rec_status_t tape_status;
static unsigned tape_stops, power_sound_calls;

bool screensaver_is_visible(void) { return saver_visible; }
static unsigned wake_kicks;

long config_get_int(const char *section, const char *key, long fallback) {
	if (!strcmp(section, "screen")) {
		if (!strcmp(key, "brightness")) return saved_brightness;
		if (!strcmp(key, "wake_hold_level")) return wake_hold;
	}
	return fallback;
}

audio_status_t audio_get_status(void) { return bt_tx ? AUDIO_STATUS_PLAYING : AUDIO_STATUS_STOPPED; }
powersound_result_t powersound_play(powersound_event_t event, bool shutdown) { (void)event; (void)shutdown; power_sound_calls++; return POWERSOUND_DISABLED; }
bool audio_output_is_bluetooth(void) { return bt_tx; }
bool btreceiver_is_streaming(void) { return bt_rx; }
bool taperecorder_active(void) { return false; }
void taperecorder_status(tape_rec_status_t *out) { *out = tape_status; }
void taperecorder_request_stop(void) { tape_stops++; }
bool tapepads_active(void) { return false; }
bool usbaudio_active(void) { return false; }
int get_volume_percent(void) { return 50; }
void set_volume_percent(int value) { assert(value == 50); }
void wifi_set_enabled_transient(bool on) { (void)on; }
void bluetooth_set_enabled_transient(bool on) { (void)on; }
void waveform_set_screen_on(bool on) { waveform_lit = on; }
void led_set_standby(bool dark) { led_dark = dark; }
void clock_remember(void) {}
bool clock_resync(void) { return false; }
void batteryhistory_init(void) {} // This display fixture must not open the history store.
void panel_touch_flush(void) {}
// Video playback releases the panel and the decoder while the screen is off;
// this fixture has no video player, and the power path only has to ask.
void videoplayer_ui_suspend(void) {}
void videoplayer_ui_resume(void) {}
bool videoplayer_ui_is_suspended(void) { return false; }
void topbar_refresh_audio_outputs(void) {}
const sysinfo_model_t *sysinfo_model(void) {
	static const sysinfo_model_t model = {.tap_wake = false};
	return &model;
}
void display_wake_begin(lv_display_t *disp) {
	(void)disp;
	assert(!power_panel_is_blanked());
	if (g_cfg.brightness_path) assert(nodes[BRIGHTNESS].value <= wake_hold);
	wake_kicks++;
}
void display_wake_end(lv_display_t *disp) { (void)disp; }
static bool fb_black;		// what an unblank would present
static unsigned pages_drawn; // anything but the dock, on a screen that is on
static bool dock_up;
void display_blacken(void) { fb_black = true; }
bool display_wait_vsync(int frames) {
	assert(nodes[BRIGHTNESS].value <= wake_hold);
	if (credible_vsync) test_ms += (uint32_t)frames * 17;
	return credible_vsync;
}

static void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *pixels) {
	fb_black = false;
	if (g_screen_on && !dock_up) pages_drawn++;
	(void)area;
	(void)pixels;
	lv_display_flush_ready(disp);
}

static void start_power(long saved, long current, long max, long hold, bool blank_control) {
	if (g_power_timer) lv_timer_delete(g_power_timer);
	bt_tx = bt_rx = false;
	wake_kicks = 0;
	write_count = 0;
	wake_hold = hold;
	saved_brightness = saved;
	nodes[BRIGHTNESS].value = current;
	nodes[MAX_BRIGHTNESS].value = max;
	nodes[BLANK].value = 0;
	for (int i = 0; i < NODE_COUNT; i++) nodes[i].available = true;
	if (max < 0) nodes[MAX_BRIGHTNESS].available = false;
	g_panel_held = g_bt_was_sounding = false;
	g_bt_quiet_at = 0;
	power_config_t cfg = {
		.brightness_path = TEST_BRIGHTNESS,
		.max_brightness_path = TEST_MAX,
		.blank_path = blank_control ? TEST_BLANK : NULL,
		.brightness = saved,
	};
	power_init(&cfg, lv_display_get_default());
}

static void assert_safe_writes(long max) {
	if (max <= 0) max = BACKLIGHT_MAX_DEFAULT;
	for (size_t i = 0; i < write_count; i++) {
		if (writes[i].node != BRIGHTNESS) continue;
		assert(writes[i].value >= 0);
		assert(max > 1 ? writes[i].value < max : writes[i].value <= max);
	}
}

static void assert_dark(bool blanked) {
	assert(fb_black); // nothing for the driver to show by itself
	assert(!power_screen_is_on());
	assert(power_panel_is_blanked() == blanked);
	assert(nodes[BRIGHTNESS].value == 0 && g_hw_brightness == 0);
	assert(!waveform_lit && led_dark);
}

static void test_levels_and_init(void) {
	assert(backlight_safe_level(LONG_MIN, 100) == 0);
	assert(backlight_safe_level(0, 100) == 0);
	assert(backlight_safe_level(1, 100) == 1);
	assert(backlight_safe_level(60, 100) == 60);
	assert(backlight_safe_level(99, 100) == 99);
	assert(backlight_safe_level(100, 100) == 99);
	assert(backlight_safe_level(LONG_MAX, 100) == 99);
	assert(backlight_safe_level(100, 0) == 99);
	assert(backlight_safe_level(100, -1) == 99);
	assert(backlight_safe_level(255, 255) == 254);
	assert(backlight_safe_level(1, 1) == 1);
	assert(backlight_safe_level(2, 2) == 1);

	const struct { long saved, current, max, requested, hardware; } cases[] = {
		{100, 60, 100, 100, 99}, // An existing saved 100% setting.
		{-1, 100, 100, 100, 99}, // Adopt full brightness from the stock player.
		{-1, 0, 100, 100, 99},   // A previous dark session: fall back to max.
		{999, 60, 100, 100, 99}, // Oversized config is normalized in memory.
		{60, 100, 100, 60, 60},
		{1, 60, 100, 5, 5},     // Preserve the UI's existing startup floor.
		{100, 60, -1, 100, 99},  // Missing max_brightness attribute.
		{100, 60, 0, 100, 99},   // Invalid max_brightness attribute.
		{255, 60, 255, 255, 254},
		{1, 0, 1, 1, 1},
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		start_power(cases[i].saved, cases[i].current, cases[i].max, 0, true);
		assert(power_get_brightness() == cases[i].requested);
		assert(nodes[BRIGHTNESS].value == cases[i].hardware);
		assert(saved_brightness == cases[i].saved); // Do not rewrite user settings.
		assert_safe_writes(cases[i].max);
	}

	start_power(100, 60, 100, 0, true);
	assert(power_get_max_brightness() == 100 && power_get_min_brightness() == 5);
	power_set_brightness(60);
	assert(power_get_brightness() == 60 && g_hw_brightness == 60);
	fade_to(100);
	assert(g_hw_brightness == 99);
	power_set_brightness(LONG_MAX);
	assert(power_get_brightness() == 100 && g_hw_brightness == 99);
	power_set_brightness(LONG_MIN);
	assert(power_get_brightness() == 1 && g_hw_brightness == 1);
	assert_safe_writes(100);
}

static void test_wake_cycles(void) {
	for (long hold = 0; hold <= 1; hold++) {
		for (int vsync = 0; vsync <= 1; vsync++) {
			credible_vsync = vsync;
			start_power(100, 60, 100, hold, true);
			for (int cycle = 0; cycle < 5; cycle++) {
				power_toggle_screen();
				assert_dark(true);
				assert(nodes[BLANK].value == FB_BLANK_POWERDOWN);
				size_t off_writes = write_count;
				power_set_brightness(100); // A dark-screen change must not light it.
				assert(write_count == off_writes);
				power_toggle_screen();
				assert(power_screen_is_on() && !power_panel_is_blanked());
				assert(nodes[BLANK].value == FB_BLANK_UNBLANK);
				assert(power_get_brightness() == 100 && g_hw_brightness == 99);
				assert(nodes[BRIGHTNESS].value == 99 && waveform_lit && !led_dark);
			}
			assert(wake_kicks == 5);
			assert_safe_writes(100);
		}
	}

	// Bluetooth TX and RX use the held-panel wake, not the blank/unblank path.
	for (int rx = 0; rx <= 1; rx++) {
		start_power(100, 60, 100, 1, true);
		bt_tx = !rx;
		bt_rx = rx;
		power_screen_off();
		assert_dark(false);
		assert(g_panel_held);
		power_screen_on();
		assert(g_hw_brightness == 99 && wake_kicks == 0);
		assert_safe_writes(100);
	}

	// A stream starting and then stopping behind a dark screen must leave the
	// backlight at zero on both panel-power transitions.
	start_power(100, 60, 100, 1, true);
	power_screen_off();
	bt_rx = true;
	panel_hold_tick(test_ms);
	assert_dark(false);
	bt_rx = false;
	panel_hold_tick(test_ms);
	test_ms += PANEL_HOLD_QUIET_MS;
	panel_hold_tick(test_ms);
	assert_dark(true);
	power_screen_on();
	assert(g_hw_brightness == 99);
	assert_safe_writes(100);

	start_power(100, 60, 100, 0, false);
	power_screen_off();
	assert_dark(false);
	power_screen_on();
	assert(g_hw_brightness == 99);
	assert_safe_writes(100);

	// The simulator has no sysfs paths and must not acquire any by accident.
	power_config_t host = {.brightness = 100};
	lv_timer_delete(g_power_timer);
	write_count = 0;
	power_init(&host, lv_display_get_default());
	power_screen_off();
	power_screen_on();
	assert(power_get_brightness() == 100 && write_count == 0);
}

static void test_screen_off_during_capture(void) {
	const struct { tape_rec_state_t state; bool record, stops; } cases[] = {
		{TAPE_REC_IDLE, false, false},
		{TAPE_REC_OPENING, false, true},
		{TAPE_REC_MONITORING, false, true},
		{TAPE_REC_OPENING, true, false},
		{TAPE_REC_RECORDING, true, false},
		{TAPE_REC_SAVING, true, false},
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		start_power(60, 60, 100, 0, true);
		tape_status = (tape_rec_status_t){.state = cases[i].state, .record = cases[i].record};
		tape_stops = 0;
		power_screen_off();
		assert_dark(true);
		assert(tape_stops == (unsigned)cases[i].stops);
	}
	tape_status = (tape_rec_status_t){0};
}

static void test_screensaver_idle_timeout(void) {
	start_power(60, 60, 100, 0, true);
	saver_visible = true;

	// Simulate the pointer staying asserted against the lock screen: LVGL sees
	// fresh activity on every poll, but no new user gesture should be needed
	// for the configured screen timeout to expire.
	test_ms += 30000;
	lv_display_trigger_activity(g_disp);
	assert(lv_display_get_inactive_time(g_disp) == 0);
	assert(input_idle_ms(test_ms) == test_ms - g_last_button_activity_ms);
	assert(input_idle_ms(test_ms) >= 30000);

	// Starting the screensaver's swipe is meaningful activity and restarts the
	// independent idle clock, even though LVGL's timestamp is not consulted.
	power_notify_activity();
	assert(input_idle_ms(test_ms) == 0);

	// Ordinary pages continue to respect LVGL touch activity as before.
	saver_visible = false;
	lv_display_trigger_activity(g_disp);
	assert(input_idle_ms(test_ms) == 0);
}

// The dock: instead of dark for as long as the cable is in.
static bool dock_agrees, dock_asked, dock_in_the_dark;
static int dock_ends;
static bool dock_hook(bool show, bool asked) {
	dock_asked = asked;
	if (show && asked && dock_in_the_dark) assert(nodes[BRIGHTNESS].value == 0);
	if (show) return dock_up = dock_agrees;
	dock_up = false;
	dock_ends++;
	return false;
}

static void test_dock(void) {
	start_power(60, 60, 100, 0, true);
	g_cfg.screen_off_enabled = true;
	g_cfg.screen_off_timeout_ms = 30000;
	power_set_dock_hook(dock_hook);

	// No cable, or nothing to show: dark, as ever. A held screen is left alone.
	dock_agrees = true;
	screen_idle_tick(30000, false);
	assert_dark(true);
	power_screen_on();
	dock_agrees = false;
	screen_idle_tick(30000, true);
	assert_dark(true);
	power_screen_on();
	dock_agrees = true;
	screen_idle_tick(29999, true);
	power_hold_screen_on(true);
	screen_idle_tick(30000, true);
	assert(!power_is_docked() && !dock_up && g_hw_brightness == 60);
	power_hold_screen_on(false);

	// Docked: at the user's own level, however long nobody touches it.
	screen_idle_tick(30000, true);
	assert(power_is_docked() && dock_up && !dock_asked && power_screen_is_on() && g_hw_brightness == 60);
	for (int i = 0; i < 50; i++) screen_idle_tick(999999, true);
	assert(power_is_docked());
	power_set_brightness(70);
	assert(g_hw_brightness == 70);
	power_undock();
	assert(!power_is_docked() && !dock_up && dock_ends == 1 && g_hw_brightness == 70 && input_idle_ms(test_ms) == 0);
	power_undock();
	assert(dock_ends == 1);

	// The power button, and the wake after it.
	screen_idle_tick(30000, true);
	power_toggle_screen();
	assert_dark(true);
	assert(!power_is_docked() && dock_ends == 2);
	power_toggle_screen();
	assert(g_hw_brightness == 70 && !power_is_docked());

	// The cable: one odd reading is not enough, a second of them is.
	screen_idle_tick(30000, true);
	screen_idle_tick(40000, false);
	screen_idle_tick(40000, true);
	for (int i = 0; i < DOCK_UNPLUG_TICKS - 1; i++) screen_idle_tick(40000, false);
	assert(power_is_docked());
	screen_idle_tick(40000, false);
	assert_dark(true);
	assert(dock_ends == 3);
	power_screen_on();

	// Out while something rings over it: back to the page, lit.
	screen_idle_tick(30000, true);
	for (int i = 0; i < DOCK_UNPLUG_TICKS; i++) screen_idle_tick(0, false);
	assert(power_screen_is_on() && !power_is_docked() && g_hw_brightness == 70 && dock_ends == 4);

	// Something that has to be read, the power menu for one, ends it too.
	screen_idle_tick(30000, true);
	power_hold_screen_on(true);
	assert(!power_is_docked() && g_hw_brightness == 70);
	power_hold_screen_on(false);

	assert_safe_writes(100);
	power_set_dock_hook(NULL);
}

bool gui_post(void (*cb)(void *), void *user) {
	(void)cb;
	(void)user;
	return true;
}

// What the button thread does with one press of the key, and the UI after it.
static void press_key(void) {
	power_notify_power_key();
	bool twice = g_power_key_twice;
	assert(g_power_button_pending);
	g_power_button_pending = g_power_key_twice = false;
	take_power_button(twice);
}

// The dock has to be there before the first frame of the wake, over the saver.
static int wakes_seen;
static bool saver_hook(void) {
	if (g_screen_on) {
		wakes_seen++;
		assert(!power_is_docked() && nodes[BRIGHTNESS].value == 0);
	}
	return false;
}

// No second press: the wait runs out.
static void leave_alone(void) {
	assert(power_screen_is_on() && g_press_timer);
	test_ms += DOUBLE_PRESS_MS + 1;
	press_alone_cb(g_press_timer);
	assert(!g_press_timer);
}

static void test_double_press(void) {
	start_power(60, 60, 100, 0, true);
	power_set_dock_hook(dock_hook);
	power_set_wake_hook(saver_hook);
	dock_agrees = true;
	dock_ends = 0;
	test_ms += 1000;

	// One press on a lit screen puts it out there and then, one on a dark one lights it.
	press_key();
	assert(power_screen_is_on() && g_press_timer && power_second_press_due());
	leave_alone();
	assert_dark(true);
	test_ms += 1000;
	assert(!power_second_press_due());
	press_key();
	assert(power_screen_is_on() && !power_is_docked() && wakes_seen == 1);

	// Two on a lit one: straight to the dock, never dark, cable or not, for as
	// long as it likes.
	test_ms += 1000;
	press_key();
	test_ms += 200;
	press_key();
	assert(wakes_seen == 1 && !g_press_timer && power_is_docked() && dock_up && dock_asked && g_hw_brightness == 60);
	for (int i = 0; i < 50; i++) screen_idle_tick(999999, false);
	assert(power_is_docked() && power_screen_is_on());

	// One there puts the screen out, and the next lights the page.
	test_ms += 1000;
	press_key();
	leave_alone();
	assert_dark(true);
	assert(!power_is_docked() && dock_ends == 1);
	test_ms += 1000;
	press_key();
	assert(power_screen_is_on() && !power_is_docked());

	// On a dark one, a slow second press still means the dock, though the lock
	// screen is lit by then; later than that it is a first one.
	test_ms += 1000;
	press_key();
	leave_alone();
	test_ms += 1000;
	press_key();
	assert(power_screen_is_on() && !power_is_docked());
	assert(power_second_press_due());
	press_key();
	assert(power_is_docked() && power_screen_is_on());
	test_ms += 1000;
	press_key();
	leave_alone();
	assert_dark(true);
	assert(!power_is_docked());

	// While the lock screen is being drawn: replaced before the light is on.
	static const uint32_t LATE[] = {365, 380, 395};
	for (int i = 0; i < 3; i++) {
		test_ms += 1000;
		key_due = test_ms + LATE[i];
		dock_in_the_dark = true;
		press_key();
		dock_in_the_dark = false;
		assert(!key_due && power_is_docked() && !g_power_button_pending && g_hw_brightness == 60);
		test_ms += 1000;
		press_key();
		leave_alone();
		assert_dark(true);
	}

	// The second while the first is still lighting the screen, early in it or
	// just as the picture is ready: the dock is the first thing to be seen.
	static const uint32_t DURING[] = {60, 150, 200, 300, 340};
	for (int i = 0; i < 5; i++) {
		test_ms += 1000;
		key_due = test_ms + DURING[i];
		dock_in_the_dark = true;
		pages_drawn = 0;
		press_key();
		dock_in_the_dark = false;
		assert(pages_drawn == 0 && !fb_black); // the lock screen never reached the panel
		assert(!key_due && power_is_docked() && !g_power_button_pending && !g_power_key_twice);
		assert(g_hw_brightness == 60);
		test_ms += 1000;
		press_key();
		leave_alone();
		assert_dark(true);
	}
	// None: lit as soon as none can follow, and dark until then whatever the
	// driver does to the backlight meanwhile.
	test_ms += 1000;
	uint32_t pressed = test_ms;
	leak_ms = 0;
	leak_due = test_ms + 290;
	press_key();
	leak_due = 0;
	assert(leak_ms == 0);
	assert(!power_is_docked() && pages_drawn && !fb_black);
	assert(test_ms - pressed <= WAKE_LOOK_MS + WAKE_HOLD_FALLBACK_MS + 20);
	test_ms += 1000;
	press_key();
	// The second one queued just as the wait runs out is left to be taken.
	g_power_button_pending = true;
	press_alone_cb(g_press_timer);
	assert(power_screen_is_on() && !g_press_timer);
	g_power_button_pending = false;
	test_ms += 1000;
	press_key();
	leave_alone();

	// Both before the UI had time for either: still two.
	test_ms += 1000;
	power_notify_power_key();
	test_ms += 150;
	pages_drawn = 0;
	press_key();
	assert(power_screen_is_on() && power_is_docked() && pages_drawn == 0);

	// One that came up by itself stays when it is asked for as well.
	power_undock();
	screen_idle_tick(999999, true);
	power_screen_on();
	g_cfg.screen_off_enabled = true;
	g_cfg.screen_off_timeout_ms = 30000;
	screen_idle_tick(999999, true);
	assert(power_is_docked() && !dock_asked && !g_dock_asked);
	take_power_button(true);
	assert(power_is_docked() && g_dock_asked);
	power_undock();

	// A wake by touch is none of the key's.
	test_ms += 1000;
	power_notify_power_button();
	g_power_button_pending = false;
	assert(!power_second_press_due());

	// Nothing to show, or something up that must be read: the page stays.
	dock_agrees = false;
	press_key();
	press_key();
	assert(!power_is_docked() && power_screen_is_on());
	dock_agrees = true;
	power_hold_screen_on(true);
	take_power_button(true);
	assert(!power_is_docked() && power_screen_is_on());
	power_hold_screen_on(false);
	power_set_dock_hook(NULL);
	power_set_wake_hook(NULL);
}

static void test_charging_screen(void) {
	start_power(100, 60, 100, 0, true);
	assert(screen_brightness() == 99);
	saved_brightness = 999;
	assert(screen_brightness() == 99);
	saved_brightness = 60;
	assert(screen_brightness() == 60);
	saved_brightness = -1;
	nodes[BRIGHTNESS].value = 100;
	assert(screen_brightness() == 99);
	nodes[BRIGHTNESS].value = 0;
	assert(screen_brightness() == 99);
	nodes[MAX_BRIGHTNESS].available = false;
	assert(screen_brightness() == 99);
	nodes[MAX_BRIGHTNESS].available = true;
	nodes[MAX_BRIGHTNESS].value = 255;
	saved_brightness = 255;
	assert(screen_brightness() == 254);

	// Exercise the separate charger-only off/wake writer as well as selection.
	nodes[MAX_BRIGHTNESS].value = 100;
	saved_brightness = 100;
	display = lv_display_get_default();
	on_level = screen_brightness();
	screen_lit = true;
	panel_off();
	assert(nodes[BRIGHTNESS].value == 0 && nodes[BLANK].value == FB_BLANK_POWERDOWN);
	panel_on();
	assert(screen_lit && nodes[BRIGHTNESS].value == 99);
	assert_safe_writes(100);
}

int main(void) {
	font_ui_14 = lv_font_montserrat_14;
	lv_init();
	lv_tick_set_cb(display_tick);
	lv_display_t *disp = lv_display_create(240, 320);
	assert(disp);
	static uint16_t pixels[240 * 20];
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
	lv_display_set_buffers(disp, pixels, NULL, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
	lv_display_set_flush_cb(disp, flush);
	test_levels_and_init();
	test_wake_cycles();
	test_screen_off_during_capture();
	test_screensaver_idle_timeout();
	test_dock();
	test_double_press();
	test_charging_screen();
	assert(power_sound_calls == 0); // screen, wake and charging transitions are not power events
	lv_timer_delete(g_power_timer);
	lv_display_delete(disp);
	lv_deinit();
	puts("power-display: all tests passed");
	return 0;
}
