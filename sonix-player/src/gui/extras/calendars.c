#include "calendars.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/ipodmarks.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/wheel.h"
#include "src/gui/time/datetext.h"
#include "src/system/core/lang.h"
#include "src/system/device/clock.h"
#include "src/system/pim/calendardb.h"

#define HEAD_H 26
#define NAMES_H 16
#define CELL_H 43
#define WEEKS 6
#define ENTRIES_MAX 40

static lv_obj_t *month_screen, *day_screen;
static ipodmenu_t *day_menu;
static lv_obj_t *month_label;
static const char *root;
static struct {
	lv_obj_t *obj, *label;
	int day;
	bool busy, today;
} cells[WEEKS * 7];
static int year, month;
static calendardb_entry_t entries[ENTRIES_MAX];
static int entry_count;

static void month_name(int which, char *out, size_t size) {
	const char *name = tr("timeset_month_names");
	for (int i = 1; i < which && strchr(name, '\n'); i++) {
		name = strchr(name, '\n') + 1;
	}
	snprintf(out, size, "%.*s", (int)strcspn(name, "\n"), name);
}

static int today(void) {
	time_t now = time(NULL);
	struct tm tm;
	localtime_r(&now, &tm);
	return calendardb_day(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

static void show_month(void) {
	char name[40], text[56];
	month_name(month, name, sizeof(name));
	snprintf(text, sizeof(text), "%s %d", name, year);
	lv_label_set_text(month_label, text);

	int first = calendardb_day(year, month, 1);
	int start = first - calendardb_weekday(first), now = today();
	for (int i = 0; i < WEEKS * 7; i++) {
		int y, m, d;
		cells[i].day = start + i;
		calendardb_date(start + i, &y, &m, &d);
		cells[i].busy = calendardb_busy(start + i);
		cells[i].today = start + i == now;
		lv_label_set_text_fmt(cells[i].label, "%d", d);
		lv_obj_set_style_text_color(cells[i].label, lv_color_hex(m == month ? 0x000000 : 0xa4a8ae), 0);
		lv_obj_invalidate(cells[i].obj);
	}
}

static void step_cb(lv_event_t *e) {
	if (ipodmenu_is_swipe()) {
		return;
	}
	int at = year * 12 + month - 1 + (int)(intptr_t)lv_event_get_user_data(e);
	if (at < 1900 * 12 || at > 2199 * 12) {
		return;
	}
	year = at / 12;
	month = at % 12 + 1;
	show_month();
}

static void entry_picked(int id) {
	// The name in full, and where it is.
	confirm_notice(entries[id].title, entries[id].place[0] ? entries[id].place : " ");
}

static void cell_cb(lv_event_t *e) {
	if (ipodmenu_is_swipe()) {
		return;
	}
	int day = cells[(intptr_t)lv_event_get_user_data(e)].day;
	entry_count = calendardb_on(day, entries, ENTRIES_MAX);
	struct tm tm = {0};
	calendardb_date(day, &tm.tm_year, &tm.tm_mon, &tm.tm_mday);
	tm.tm_year -= 1900;
	tm.tm_mon -= 1;
	tm.tm_wday = calendardb_weekday(day);
	char text[64];
	datetext_format(&tm, text, sizeof(text));
	ipodmenu_set_title(day_menu, text);
	ipodmenu_clear(day_menu);
	for (int i = 0; i < entry_count; i++) {
		char when[24] = "";
		if (entries[i].minute >= 0) {
			clock_format_hm(when, sizeof(when), entries[i].minute / 60, entries[i].minute % 60);
		}
		ipodmenu_add_text(day_menu, entries[i].title, when[0] ? when : tr("calendar_all_day"), entry_picked, i);
	}
	ipodmenu_set_note(day_menu, entry_count					? NULL
								: calendardb_count() == 0 ? tr("calendar_no_files")
														  : tr("calendar_empty"));
	switch_screen(day_screen);
}

static void cell_draw_cb(lv_event_t *e) {
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	lv_obj_t *obj = lv_event_get_target_obj(e);
	int w = lv_obj_get_width(obj), h = lv_obj_get_height(obj);
	bool chosen = lv_obj_has_state(obj, WHEEL_CHOSEN);
	if (chosen) {
		ipodmenu_draw_blue(e, w, h, false);
	} else if (cells[i].today) {
		ipodmarks_rect(e, 0, 0, w, h, 0xd5e2f2, LV_OPA_COVER);
	}
	ipodmarks_rect(e, 0, h - 1, w, 1, 0xc9ccd1, LV_OPA_COVER);
	ipodmarks_rect(e, w - 1, 0, 1, h, 0xc9ccd1, LV_OPA_COVER);
	if (cells[i].busy) {
		ipodmarks_rect(e, w / 2 - 3, h - 11, 5, 5, chosen ? 0xffffff : 0xc43c35, LV_OPA_COVER);
	}
}

// A filled triangle, pointing back or on.
static void arrow_draw_cb(lv_event_t *e) {
	bool on = lv_event_get_user_data(e) == (void *)(intptr_t)1;
	lv_obj_t *obj = lv_event_get_target_obj(e);
	bool chosen = lv_obj_has_state(obj, WHEEL_CHOSEN);
	int w = lv_obj_get_width(obj), h = lv_obj_get_height(obj);
	if (chosen) {
		ipodmenu_draw_blue(e, w, h, false);
	}
	for (int y = 0; y < 11; y++) {
		int len = LV_MIN(y, 10 - y) + 2;
		ipodmarks_rect(e, on ? w / 2 - 3 : w / 2 + 4 - len, (h - 11) / 2 + y, len, 1, chosen ? 0xffffff : 0x3c3f42,
					   LV_OPA_COVER);
	}
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t draw, lv_event_cb_t cb, int value) {
	lv_obj_t *obj = lv_obj_create(parent);
	lv_obj_remove_style_all(obj);
	lv_obj_set_pos(obj, x, y);
	lv_obj_set_size(obj, w, h);
	lv_obj_set_scrollable(obj, false);
	lv_obj_set_event_bubble(obj, true);
	lv_obj_add_event_cb(obj, draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)value);
	lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, (void *)(intptr_t)value);
	return obj;
}

void calendars_open(void) {
	char folder[PATH_MAX];
	snprintf(folder, sizeof(folder), "%s/Calendars", root);
	calendardb_load(folder);
	int d;
	calendardb_date(today(), &year, &month, &d);
	show_month();
	switch_screen(month_screen);
}

void calendars_init(gui_config_t *cfg) {
	root = cfg->sd_root_path ? cfg->sd_root_path : "";
	int w = (int)cfg->screen_width;

	month_screen = lv_obj_create(NULL);
	lv_obj_t *page = ipodmenu_plain_page(month_screen, "calendars");
	box(page, 0, 0, 40, HEAD_H, arrow_draw_cb, step_cb, -1);
	box(page, w - 40, 0, 40, HEAD_H, arrow_draw_cb, step_cb, 1);
	month_label = lv_label_create(page);
	lv_obj_set_style_text_font(month_label, &font_ipod_title, 0);
	lv_obj_set_style_text_color(month_label, lv_color_black(), 0);
	lv_obj_align(month_label, LV_ALIGN_TOP_MID, 0, 4);

	for (int i = 0; i < 7; i++) {
		int x = w * i / 7;
		lv_obj_t *name = lv_label_create(page);
		lv_label_set_text(name, tr(DATETEXT_DAYS[(i + 6) % 7]));
		lv_label_set_long_mode(name, LV_LABEL_LONG_CLIP);
		lv_obj_set_style_text_font(name, &font_ipod_clock, 0);
		lv_obj_set_style_text_color(name, lv_color_hex(0x5a5f66), 0);
		lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
		lv_obj_set_pos(name, x, HEAD_H);
		lv_obj_set_size(name, w * (i + 1) / 7 - x, NAMES_H);
	}
	for (int i = 0; i < WEEKS * 7; i++) {
		int x = w * (i % 7) / 7;
		cells[i].obj = box(page, x, HEAD_H + NAMES_H + i / 7 * CELL_H, w * (i % 7 + 1) / 7 - x, CELL_H, cell_draw_cb,
						   cell_cb, i);
		cells[i].label = lv_label_create(cells[i].obj);
		lv_obj_set_style_text_font(cells[i].label, &font_ipod_title, 0);
		lv_obj_align(cells[i].label, LV_ALIGN_TOP_MID, 0, 7);
	}

	day_screen = lv_obj_create(NULL);
	day_menu = ipodmenu_build(day_screen, "calendars");
}
