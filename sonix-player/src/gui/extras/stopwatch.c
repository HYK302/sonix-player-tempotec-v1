#include "stopwatch.h"

#include <stdio.h>
#include <time.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"

#define HEAD_H 90
#define LAPS_MAX 99
#define TICK_MS 50

lv_obj_t *stopwatch_screen;

static ipodmenu_t *menu;
static lv_obj_t *digits;
static long long kept;	// what was on it when it was last stopped
static long long since; // when it was last started, or 0 while it stands
static long long laps[LAPS_MAX];
static int lap_count;

// A clock that standby does not stop.
static long long now_ms(void) {
	struct timespec ts;
#ifdef CLOCK_BOOTTIME
	clock_gettime(CLOCK_BOOTTIME, &ts);
#else
	clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 + 1;
}

static long long elapsed(void) { return kept + (since ? now_ms() - since : 0); }

static void format(long long ms, char *out, size_t size) {
	int hundredths = (int)(ms / 10 % 100), seconds = (int)(ms / 1000 % 60), minutes = (int)(ms / 60000 % 60);
	int hours = (int)(ms / 3600000);
	if (hours) {
		snprintf(out, size, "%d:%02d:%02d.%d", hours, minutes, seconds, hundredths / 10);
	} else {
		snprintf(out, size, "%02d:%02d.%02d", minutes, seconds, hundredths);
	}
}

static void show_time(void) {
	char text[32];
	format(elapsed(), text, sizeof(text));
	lv_label_set_text(digits, text);
}

static bool is_running(void) { return since != 0; }
static bool is_fresh(void) { return !since && !kept; }
static bool is_stopped(void) { return !since && kept; }

static void rebuild(void);

static void start(void) { since = now_ms(); }

static void stop(void) {
	kept = elapsed();
	since = 0;
	show_time();
}

static void lap(void) {
	if (lap_count < LAPS_MAX) {
		laps[lap_count++] = elapsed();
	}
	rebuild();
}

static void reset(void) {
	kept = since = 0;
	lap_count = 0;
	rebuild();
	show_time();
}

static const ipodmenu_item_t ITEMS[] = {
	{.label = "time_start", .action = start, .shown = is_fresh, .at_once = true},
	{.label = "stop", .action = stop, .shown = is_running, .at_once = true},
	{.label = "time_resume", .action = start, .shown = is_stopped, .at_once = true},
	{.label = "stopwatch_lap", .action = lap, .shown = is_running, .at_once = true},
	{.label = "reset", .action = reset, .shown = is_stopped, .at_once = true},
};

// The newest lap first, each with its own length.
static void rebuild(void) {
	ipodmenu_clear(menu);
	ipodmenu_add_items(menu, ITEMS, (int)(sizeof(ITEMS) / sizeof(ITEMS[0])));
	for (int i = lap_count - 1; i >= 0; i--) {
		char name[48], length[32];
		snprintf(name, sizeof(name), "%s %d", tr("stopwatch_lap"), i + 1);
		format(laps[i] - (i ? laps[i - 1] : 0), length, sizeof(length));
		ipodmenu_add_text(menu, name, length, NULL, i);
	}
}

static void tick_cb(lv_timer_t *timer) {
	(void)timer;
	if (is_running() && lv_screen_active() == stopwatch_screen && power_screen_is_on()) {
		show_time();
	}
}

void stopwatch_init(void) {
	stopwatch_screen = lv_obj_create(NULL);
	menu = ipodmenu_build(stopwatch_screen, "stopwatch");
	lv_obj_t *head = ipodmenu_head(menu, HEAD_H);
	digits = lv_label_create(head);
	lv_obj_set_style_text_font(digits, &font_ipod_digits, 0);
	lv_obj_set_style_text_color(digits, lv_color_black(), 0);
	lv_obj_center(digits);
	show_time();
	rebuild();
	power_pause_in_standby(lv_timer_create(tick_cb, TICK_MS, NULL));
}
