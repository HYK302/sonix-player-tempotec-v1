#include "timepage.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "src/gui/board_profile.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/time/time_icon.h"
#include "src/gui/video/videoplayer_ui.h"
#include "src/system/audio/alarmsound.h"
#include "src/system/core/lang.h"
#include "src/system/device/alarmclock.h"
#include "src/system/device/clock.h"
#include "src/system/device/power.h"

#define SNOOZE_MINUTES 5
#define RING_MS (60 * 1000) // unanswered, the sound stops here and the card stays

lv_obj_t *time_screen;
lv_obj_t *timer_screen;
lv_obj_t *alarms_screen;
lv_obj_t *alarmedit_screen;

static void repaint(void);

// ---------------------------------------------------------------------------
// Shared pieces
// ---------------------------------------------------------------------------

#define MAX_BUTTONS 8
static struct {
	lv_obj_t *button;
	const char *text;
	bool accent;
} buttons[MAX_BUTTONS];
static int button_count;

#define MAX_ROLLERS 6
static lv_obj_t *rollers[MAX_ROLLERS];
static int roller_count;

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, bool accent, lv_event_cb_t cb) {
	lv_obj_t *button = lv_btn_create(parent);
	lv_obj_set_height(button, bp_pick(48, 64));
	lv_obj_set_style_radius(button, bp_pick(10, 12), 0);
	lv_obj_set_style_shadow_width(button, 0, 0);
	if (accent) {
		lv_obj_set_style_border_width(button, 0, 0);
		lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
	} else {
		lv_obj_add_style(button, &theme_style_switch, 0);
	}
	lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *label = lv_label_create(button);
	lv_label_set_text(label, tr(text));
	lv_obj_set_style_text_font(label, &font_ui_24, 0);
	lv_obj_center(label);

	if (button_count < MAX_BUTTONS) {
		buttons[button_count].button = button;
		buttons[button_count].text = text;
		buttons[button_count++].accent = accent;
	}
	return button;
}

static void button_text(lv_obj_t *button, const char *text) {
	lv_label_set_text(lv_obj_get_child(button, 0), tr(text));
}

// A language change finds a label's key by the word it shows, and words such as
// "Off" or "Delete" stand for several: say again which ones are meant here.
static void buttons_say(void) {
	for (int i = 0; i < button_count; i++) {
		button_text(buttons[i].button, buttons[i].text);
	}
}

static lv_obj_t *plain_box(lv_obj_t *parent, lv_flex_flow_t flow) {
	lv_obj_t *box = lv_obj_create(parent);
	lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(box, 0, 0);
	lv_obj_set_style_pad_all(box, 0, 0);
	lv_obj_set_style_pad_gap(box, bp_pick(8, 12), 0);
	lv_obj_set_scrollable(box, false);
	lv_obj_set_event_bubble(box, true);
	lv_obj_set_flex_flow(box, flow);
	lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	return box;
}

static lv_obj_t *card_box(lv_obj_t *parent) {
	lv_obj_t *card = plain_box(parent, LV_FLEX_FLOW_ROW);
	lv_obj_add_style(card, &theme_style_card, 0);
	lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(card, bp_pick(bp_tile_radius(), 12), 0);
	lv_obj_set_style_shadow_width(card, 0, 0);
	lv_obj_set_style_pad_all(card, bp_pick(8, 16), 0);
	lv_obj_set_style_pad_gap(card, bp_pick(5, 10), 0);
	return card;
}

// Two digits from 0 to 59, and one list for every wheel: a roller keeps the
// pointer it is given.
static const char *numbers(int from, int last) {
	static char list[60 * 3 + 1], hours12[12 * 3 + 1], hours24[24 * 3 + 1];
	char *out = from ? hours12 : last == 23 ? hours24 : list;
	if (!out[0]) {
		if (from) {
			strcpy(out, "12\n1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11");
		} else {
			for (int i = 0; i <= last; i++) {
				sprintf(out + i * 3, i == last ? "%02d" : "%02d\n", i);
			}
		}
	}
	return out;
}

static lv_obj_t *make_roller(lv_obj_t *parent, const char *options, int width) {
	lv_obj_t *roller = lv_roller_create(parent);
	lv_roller_set_options(roller, options, LV_ROLLER_MODE_NORMAL);
	lv_obj_set_width(roller, width);
	lv_obj_set_style_bg_opa(roller, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(roller, 0, 0);
	lv_obj_set_style_shadow_width(roller, 0, 0);
	lv_obj_set_style_text_font(roller, &font_ui_24, 0);
	lv_obj_set_style_text_line_space(roller, bp_pick(6, 14), 0);
	lv_obj_set_style_bg_opa(roller, LV_OPA_COVER, LV_PART_SELECTED);
	lv_obj_set_style_radius(roller, bp_pick(8, 10), LV_PART_SELECTED);
	lv_obj_set_style_text_font(roller, &font_ui_24_bold, LV_PART_SELECTED);
	// Last: it works the height out from the font and spacing then in force.
	lv_roller_set_visible_row_count(roller, 3);
	if (roller_count < MAX_ROLLERS) {
		rollers[roller_count++] = roller;
	}
	return roller;
}

static void unit(lv_obj_t *parent, const char *text) {
	lv_obj_t *label = lv_label_create(parent);
	lv_label_set_text(label, text);
	lv_obj_add_style(label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(label, &font_ui_20, 0);
}

static int picked(lv_obj_t *roller) { return (int)lv_roller_get_selected(roller); }
static void pick(lv_obj_t *roller, int value) { lv_roller_set_selected(roller, (uint32_t)value, LV_ANIM_OFF); }

// ---------------------------------------------------------------------------
// The timer
// ---------------------------------------------------------------------------

static lv_obj_t *timer_wheels, *timer_running, *timer_left_label;
static lv_obj_t *timer_h, *timer_m, *timer_s;
static lv_obj_t *timer_go, *timer_cancel;

static void timer_paint(void) {
	alarmclock_timer_state_t state = alarmclock_timer_state();
	bool idle = state == ALARMCLOCK_TIMER_IDLE;
	lv_obj_set_hidden(timer_wheels, !idle);
	lv_obj_set_hidden(timer_running, idle);
	lv_obj_set_hidden(timer_cancel, idle);
	button_text(timer_go, idle ? "time_start" : state == ALARMCLOCK_TIMER_RUNNING ? "time_pause" : "time_resume");
	if (!idle) {
		unsigned left = alarmclock_timer_left();
		char text[16];
		if (left >= 3600) {
			snprintf(text, sizeof(text), "%u:%02u:%02u", left / 3600 % 100, left / 60 % 60, left % 60);
		} else {
			snprintf(text, sizeof(text), "%02u:%02u", left / 60, left % 60);
		}
		if (strcmp(lv_label_get_text(timer_left_label), text) != 0) {
			lv_label_set_text(timer_left_label, text);
		}
	}
}

static void timer_loaded_cb(lv_event_t *e) {
	(void)e;
	unsigned last = alarmclock_timer_last();
	pick(timer_h, (int)(last / 3600));
	pick(timer_m, (int)(last / 60 % 60));
	pick(timer_s, (int)(last % 60));
	buttons_say();
	timer_paint();
}

static void today_paint(void);

static void timer_tick_cb(lv_timer_t *t) {
	(void)t;
	if (lv_screen_active() == timer_screen) {
		timer_paint();
	} else if (lv_screen_active() == alarms_screen) {
		today_paint();
	}
}

static void timer_go_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	switch (alarmclock_timer_state()) {
	case ALARMCLOCK_TIMER_IDLE:
		alarmclock_timer_start((uint32_t)(picked(timer_h) * 3600 + picked(timer_m) * 60 + picked(timer_s)));
		break;
	case ALARMCLOCK_TIMER_RUNNING:
		alarmclock_timer_pause();
		break;
	case ALARMCLOCK_TIMER_PAUSED:
		alarmclock_timer_resume();
		break;
	}
	timer_paint();
}

static void timer_cancel_cb(lv_event_t *e) {
	(void)e;
	if (!switcher_back_drag_active()) {
		alarmclock_timer_cancel();
		timer_paint();
	}
}

static void timer_build(gui_config_t *cfg) {
	lv_obj_t *page = settingsrow_page(timer_screen, cfg, "timer");
	lv_obj_set_style_pad_gap(page, bp_pick(10, 18), 0);

	timer_wheels = card_box(page);
	int width = bp_pick(44, 84);
	timer_h = make_roller(timer_wheels, numbers(0, 23), width);
	unit(timer_wheels, "h");
	timer_m = make_roller(timer_wheels, numbers(0, 59), width);
	unit(timer_wheels, "m");
	timer_s = make_roller(timer_wheels, numbers(0, 59), width);
	unit(timer_wheels, "s");

	timer_running = card_box(page);
	lv_obj_set_height(timer_running, bp_pick(120, 200));
	timer_left_label = lv_label_create(timer_running);
	lv_label_set_text(timer_left_label, "");
	lv_obj_add_style(timer_left_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(timer_left_label, &font_ui_64_bold, 0);

	lv_obj_t *row = plain_box(page, LV_FLEX_FLOW_ROW);
	timer_cancel = make_button(row, "cancel", false, timer_cancel_cb);
	lv_obj_set_flex_grow(timer_cancel, 1);
	timer_go = make_button(row, "time_start", true, timer_go_cb);
	lv_obj_set_flex_grow(timer_go, 1);

	lv_obj_add_event_cb(timer_screen, timer_loaded_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
	timer_loaded_cb(NULL);
	power_pause_in_standby(lv_timer_create(timer_tick_cb, 250, NULL));
}

// ---------------------------------------------------------------------------
// The alarms
// ---------------------------------------------------------------------------

static struct {
	lv_obj_t *row, *time, *days, *toggle;
} alarm_rows[ALARMCLOCK_MAX];
static lv_obj_t *alarm_today, *alarm_add_row, *alarm_note;

static lv_obj_t *edit_h, *edit_m, *edit_ampm, *edit_days, *edit_delete;
static lv_obj_t *day_pills[7];
static int edit_index; // -1: a new one
static alarmclock_alarm_t edit;

static const char *const DAY_NAMES[7] = {"time_mon", "time_tue", "time_wed", "time_thu", "time_fri", "time_sat", "time_sun"};

static void days_text(unsigned days, char *out, size_t size) {
	const char *whole = days == 0					   ? "time_once"
						: days == ALARMCLOCK_EVERY_DAY ? "time_every_day"
						: days == 0x1f				   ? "time_weekdays"
						: days == 0x60				   ? "time_weekends"
													   : NULL;
	if (whole) {
		snprintf(out, size, "%s", tr(whole));
		return;
	}
	size_t used = 0;
	out[0] = '\0';
	for (int i = 0; i < 7; i++) {
		if (days >> i & 1 && used < size) {
			used += (size_t)snprintf(out + used, size - used, "%s%s", used ? " " : "", tr(DAY_NAMES[i]));
		}
	}
}

// "Sun, Dec 27 · 14:05", in the order the language writes it: {w} is the day of
// the week, {d} the day, {n} the month's number, {m} its name, {b} the first
// three letters of that.
static void today_paint(void) {
	struct tm now;
	bool known = alarmclock_now(&now);
	lv_obj_set_hidden(alarm_today, !known);
	if (!known) {
		return;
	}
	const char *month = tr("timeset_month_names");
	for (int i = 0; i < now.tm_mon && strchr(month, '\n'); i++) {
		month = strchr(month, '\n') + 1;
	}
	int month_len = (int)strcspn(month, "\n");

	char text[128];
	size_t used = 0;
	for (const char *p = tr("time_date_format"); *p && used < sizeof(text) - 1;) {
		char *out = text + used;
		size_t room = sizeof(text) - used;
		int wrote = 1;
		if (p[0] == '{' && p[1] && p[2] == '}') {
			switch (p[1]) {
			case 'w': wrote = snprintf(out, room, "%s", tr(DAY_NAMES[(now.tm_wday + 6) % 7])); break;
			case 'd': wrote = snprintf(out, room, "%d", now.tm_mday); break;
			case 'n': wrote = snprintf(out, room, "%02d", now.tm_mon + 1); break;
			case 'm': wrote = snprintf(out, room, "%.*s", month_len, month); break;
			case 'b': wrote = snprintf(out, room, "%.*s", LV_MIN(month_len, 3), month); break;
			default: wrote = 0; break;
			}
			p += 3;
		} else {
			*out = *p++;
		}
		used = LV_MIN(used + (size_t)wrote, sizeof(text) - 1);
	}
	text[used] = '\0';

	char hm[16];
	clock_format_hm(hm, sizeof(hm), now.tm_hour, now.tm_min);
	snprintf(text + used, sizeof(text) - used, " · %s", hm);
	if (strcmp(lv_label_get_text(alarm_today), text) != 0) {
		lv_label_set_text(alarm_today, text);
	}
}

static void alarms_paint(void) {
	today_paint();
	int count = alarmclock_count();
	for (int i = 0; i < ALARMCLOCK_MAX; i++) {
		alarmclock_alarm_t a;
		bool there = alarmclock_get(i, &a);
		lv_obj_set_hidden(alarm_rows[i].row, !there);
		if (!there) {
			continue;
		}
		char text[96];
		clock_format_hm(text, sizeof(text), a.hour, a.minute);
		lv_label_set_text(alarm_rows[i].time, text);
		days_text(a.days, text, sizeof(text));
		lv_label_set_text(alarm_rows[i].days, text);
		lv_obj_set_state(alarm_rows[i].toggle, LV_STATE_CHECKED, a.enabled);
	}
	lv_obj_set_hidden(alarm_add_row, count >= ALARMCLOCK_MAX);
	lv_label_set_text(alarm_note, tr(clock_is_set() ? "time_alarm_note" : "time_clock_not_set"));
}

static void alarms_loaded_cb(lv_event_t *e) {
	(void)e;
	alarms_paint();
}

static void alarm_toggle_cb(lv_event_t *e) {
	int index = (int)(intptr_t)lv_event_get_user_data(e);
	alarmclock_alarm_t a;
	if (alarmclock_get(index, &a)) {
		a.enabled = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
		alarmclock_set(index, &a);
	}
}

static void edit_paint_days(void) {
	char text[96];
	days_text(edit.days, text, sizeof(text));
	lv_label_set_text(edit_days, text);
	for (int i = 0; i < 7; i++) {
		button_text(day_pills[i], DAY_NAMES[i]);
		settingsrow_pill_active(day_pills[i], edit.days >> i & 1);
	}
}

static void edit_open(int index) {
	edit_index = index;
	if (index < 0 || !alarmclock_get(index, &edit)) {
		edit_index = -1;
		edit = (alarmclock_alarm_t){.enabled = true, .hour = 7};
	}
	bool h24 = clock_use_24h();
	lv_roller_set_options(edit_h, h24 ? numbers(0, 23) : numbers(12, 11), LV_ROLLER_MODE_NORMAL);
	lv_roller_set_visible_row_count(edit_h, 3);
	lv_obj_set_hidden(edit_ampm, h24);
	pick(edit_h, h24 ? edit.hour : edit.hour % 12);
	pick(edit_ampm, edit.hour >= 12);
	pick(edit_m, edit.minute);
	buttons_say();
	edit_paint_days();
	lv_obj_set_hidden(edit_delete, edit_index < 0);
	switch_screen(alarmedit_screen);
}

static void alarm_open_cb(lv_event_t *e) {
	if (!switcher_back_drag_active()) {
		edit_open((int)(intptr_t)lv_event_get_user_data(e));
	}
}

static void day_cb(lv_event_t *e) {
	edit.days ^= 1u << (int)(intptr_t)lv_event_get_user_data(e);
	edit_paint_days();
}

static void edit_save_cb(lv_event_t *e) {
	(void)e;
	if (switcher_back_drag_active()) {
		return;
	}
	edit.hour = picked(edit_h);
	if (!clock_use_24h()) {
		edit.hour += picked(edit_ampm) ? 12 : 0;
	}
	edit.minute = picked(edit_m);
	edit.enabled = true; // whoever sets a time wants it to ring
	if (edit_index < 0) {
		alarmclock_add(&edit);
	} else {
		alarmclock_set(edit_index, &edit);
	}
	switch_screen_return_to(alarms_screen);
}

static void edit_delete_cb(lv_event_t *e) {
	(void)e;
	if (!switcher_back_drag_active()) {
		alarmclock_remove(edit_index);
		switch_screen_return_to(alarms_screen);
	}
}

static void alarms_build(gui_config_t *cfg) {
	lv_obj_t *page = settingsrow_page(alarms_screen, cfg, "alarm");
	alarm_today = lv_label_create(page);
	lv_obj_set_width(alarm_today, lv_pct(100));
	lv_label_set_long_mode(alarm_today, LV_LABEL_LONG_WRAP);
	lv_obj_set_style_text_align(alarm_today, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(alarm_today, &theme_style_text, 0);
	lv_obj_set_style_text_font(alarm_today, &font_ui_24, 0);
	lv_obj_set_style_pad_bottom(alarm_today, 4, 0);
	for (int i = 0; i < ALARMCLOCK_MAX; i++) {
		void *index = (void *)(intptr_t)i;
		lv_obj_t *row = card_box(page);
		lv_obj_set_clickable(row, true);
		lv_obj_add_style(row, &theme_style_card_pressed, LV_STATE_PRESSED);
		lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
		lv_obj_add_event_cb(row, alarm_open_cb, LV_EVENT_CLICKED, index);

		lv_obj_t *text = plain_box(row, LV_FLEX_FLOW_COLUMN);
		lv_obj_set_clickable(text, false);
		lv_obj_set_width(text, 0);
		lv_obj_set_flex_grow(text, 1);
		lv_obj_set_style_pad_gap(text, 0, 0);
		lv_obj_set_flex_align(text, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

		alarm_rows[i].row = row;
		alarm_rows[i].time = lv_label_create(text);
		lv_obj_add_style(alarm_rows[i].time, &theme_style_text, 0);
		lv_obj_set_style_text_font(alarm_rows[i].time, &font_ui_28, 0);
		alarm_rows[i].days = lv_label_create(text);
		lv_obj_set_width(alarm_rows[i].days, lv_pct(100));
		lv_label_set_long_mode(alarm_rows[i].days, LV_LABEL_LONG_WRAP);
		lv_obj_add_style(alarm_rows[i].days, &theme_style_text_dim, 0);
		lv_obj_set_style_text_font(alarm_rows[i].days, &font_ui_18, 0);

		alarm_rows[i].toggle = lv_switch_create(row);
		lv_obj_set_size(alarm_rows[i].toggle, bp_pick(48, 68), bp_pick(28, 36));
		lv_obj_set_ext_click_area(alarm_rows[i].toggle, 10);
		theme_apply_switch(alarm_rows[i].toggle);
		lv_obj_add_event_cb(alarm_rows[i].toggle, alarm_toggle_cb, LV_EVENT_VALUE_CHANGED, index);
	}
	alarm_add_row = settingsrow_action(page, "time_add_alarm", alarm_open_cb, (void *)(intptr_t)-1);

	alarm_note = lv_label_create(page);
	lv_obj_set_width(alarm_note, lv_pct(100));
	lv_label_set_long_mode(alarm_note, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(alarm_note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(alarm_note, &font_ui_18, 0);
	lv_obj_set_style_pad_top(alarm_note, 4, 0);

	lv_obj_add_event_cb(alarms_screen, alarms_loaded_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
	alarms_paint();
}

static void edit_build(gui_config_t *cfg) {
	lv_obj_t *page = settingsrow_page(alarmedit_screen, cfg, "alarm");
	lv_obj_set_style_pad_gap(page, bp_pick(8, 14), 0);

	lv_obj_t *wheels = card_box(page);
	edit_h = make_roller(wheels, numbers(0, 23), bp_pick(58, 110));
	unit(wheels, ":");
	edit_m = make_roller(wheels, numbers(0, 59), bp_pick(58, 110));
	edit_ampm = make_roller(wheels, tr("timeset_am_pm"), bp_pick(52, 92));

	lv_obj_t *pills;
	lv_obj_t *repeat = settingsrow_pills(page, "time_repeat", &pills);
	edit_days = lv_label_create(repeat);
	lv_obj_move_to_index(edit_days, 1); // under the title, above the days
	lv_obj_set_width(edit_days, lv_pct(100));
	lv_label_set_long_mode(edit_days, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(edit_days, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(edit_days, &font_ui_18, 0);
	for (int i = 0; i < 7; i++) {
		day_pills[i] = settingsrow_pill(pills, DAY_NAMES[i], i, day_cb);
	}

	lv_obj_t *row = plain_box(page, LV_FLEX_FLOW_ROW);
	edit_delete = make_button(row, "delete", false, edit_delete_cb);
	lv_obj_set_flex_grow(edit_delete, 1);
	lv_obj_t *save = make_button(row, "time_save", true, edit_save_cb);
	lv_obj_set_flex_grow(save, 1);
}

// ---------------------------------------------------------------------------
// Ringing
// ---------------------------------------------------------------------------

static lv_obj_t *veil, *ring_card, *ring_title, *ring_text, *ring_snooze;
static bool ringing; // the sound is on; the card may outlast it
static uint32_t ring_since;
static bool ring_is_alarm;
static int ring_hour, ring_minute;

static void ring_quiet(void) {
	if (ringing) {
		ringing = false;
		alarmsound_stop();
		power_notify_activity(); // the full screen timeout from here
		lv_display_trigger_activity(lv_display_get_default());
	}
}

static void ring_close(bool snooze) {
	ring_quiet();
	if (snooze && ring_is_alarm) {
		alarmclock_snooze(ring_hour, ring_minute, SNOOZE_MINUTES);
	}
	if (!lv_obj_is_hidden(veil)) {
		lv_obj_set_hidden(veil, true);
		videoplayer_ui_resume();
	}
}

static void ring_dismiss_cb(lv_event_t *e) {
	(void)e;
	ring_close(false);
}

static void ring_snooze_cb(lv_event_t *e) {
	(void)e;
	ring_close(true);
}

// The power button while it rings: the one control that needs no looking for.
static bool ring_power_button(void) {
	if (!ringing) {
		return false;
	}
	ring_close(true);
	return true;
}

static void ring_open(alarmclock_event_t event) {
	ring_is_alarm = event == ALARMCLOCK_ALARM;
	buttons_say();
	timer_paint();
	lv_label_set_text(ring_title, tr(ring_is_alarm ? "alarm" : "timer"));
	if (ring_is_alarm) {
		char text[16];
		clock_format_hm(text, sizeof(text), ring_hour, ring_minute);
		lv_label_set_text(ring_text, text);
	} else {
		lv_label_set_text(ring_text, tr("time_is_up"));
	}
	lv_obj_set_style_text_font(ring_text, ring_is_alarm ? &font_ui_64_bold : &font_ui_26, 0);
	lv_obj_set_hidden(ring_snooze, !ring_is_alarm);

	videoplayer_ui_suspend(); // a video is drawn over everything LVGL draws
	lv_obj_set_hidden(veil, false);
	power_screen_on();
	lv_obj_move_foreground(veil); // over the screensaver that the wake brought up
	theme_glass_dialog(ring_card);

	ringing = true;
	ring_since = lv_tick_get();
	alarmsound_start();
}

static void ring_tick_cb(lv_timer_t *t) {
	(void)t;
	if (ringing) {
		if (alarmsound_interrupted()) {
			ring_close(false); // music was started from a key: that is an answer
		} else if (lv_tick_elaps(ring_since) >= RING_MS) {
			ring_quiet();
		} else {
			power_notify_activity();
			lv_display_trigger_activity(lv_display_get_default());
		}
		return;
	}
	alarmclock_event_t event = alarmclock_tick(&ring_hour, &ring_minute);
	if (event != ALARMCLOCK_NOTHING) {
		ring_open(event);
		if (lv_screen_active() == alarms_screen) {
			alarms_paint(); // one that rings once has just switched itself off
		}
	}
}

static void veil_cb(lv_event_t *e) { (void)e; }

void timepage_ring_init(gui_config_t *cfg) {
	veil = lv_obj_create(lv_layer_top());
	lv_obj_set_size(veil, lv_pct(100), lv_pct(100));
	lv_obj_set_style_bg_color(veil, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(veil, LV_OPA_60, 0);
	lv_obj_set_style_border_width(veil, 0, 0);
	lv_obj_set_style_radius(veil, 0, 0);
	lv_obj_set_style_pad_all(veil, 0, 0);
	lv_obj_set_scrollable(veil, false);
	lv_obj_set_hidden(veil, true);
	lv_obj_add_event_cb(veil, veil_cb, LV_EVENT_CLICKED, NULL);

	ring_card = card_box(veil);
	lv_obj_set_width(ring_card, LV_MIN(bp_pick(216, 400), (int)cfg->screen_width - 24));
	lv_obj_center(ring_card);
	lv_obj_set_flex_flow(ring_card, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_radius(ring_card, bp_pick(14, 18), 0);
	lv_obj_set_style_pad_all(ring_card, bp_pick(14, 22), 0);
	lv_obj_set_style_pad_gap(ring_card, bp_pick(10, 14), 0);

	ring_title = lv_label_create(ring_card);
	lv_obj_add_style(ring_title, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(ring_title, &font_ui_24, 0);
	ring_text = lv_label_create(ring_card);
	lv_obj_set_width(ring_text, lv_pct(100));
	lv_label_set_long_mode(ring_text, LV_LABEL_LONG_WRAP);
	lv_obj_set_style_text_align(ring_text, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(ring_text, &theme_style_text, 0);

	ring_snooze = make_button(ring_card, "time_snooze", false, ring_snooze_cb);
	lv_obj_set_width(ring_snooze, lv_pct(100));
	lv_obj_t *dismiss = make_button(ring_card, "time_dismiss", true, ring_dismiss_cb);
	lv_obj_set_width(dismiss, lv_pct(100));

	repaint();
	power_set_button_hook(ring_power_button);
	// Not paused in standby: the screen being off is when it matters.
	lv_timer_create(ring_tick_cb, 500, NULL);
}

// ---------------------------------------------------------------------------

// The colours set by hand, which a theme change does not reach by itself.
static void repaint(void) {
	for (int i = 0; i < button_count; i++) {
		bool accent = buttons[i].accent;
		if (accent) {
			lv_obj_set_style_bg_color(buttons[i].button, theme()->accent, 0);
		}
		lv_obj_set_style_text_color(lv_obj_get_child(buttons[i].button, 0),
									accent ? theme_on_accent() : theme()->text_primary, 0);
		theme_glass_action_button(buttons[i].button, accent);
	}
	for (int i = 0; i < roller_count; i++) {
		lv_obj_set_style_text_color(rollers[i], theme()->text_secondary, 0);
		lv_obj_set_style_bg_color(rollers[i], theme()->surface_pressed, LV_PART_SELECTED);
		lv_obj_set_style_text_color(rollers[i], theme()->accent, LV_PART_SELECTED);
	}
	edit_paint_days();
}

void timepage_init(gui_config_t *cfg) {
	timer_build(cfg);
	alarms_build(cfg);
	edit_build(cfg);
	const grid_entry_t entries[] = {
		{"timer", &icon_timer_menu, &timer_screen, NULL},
		{"alarm", &icon_alarm_menu, &alarms_screen, NULL},
	};
	gridpage_build(time_screen, cfg, entries, 2, 2, 3, true);
	settingsrow_title(time_screen, cfg, "time");
	repaint();
	theme_register_refresh(repaint);
}
