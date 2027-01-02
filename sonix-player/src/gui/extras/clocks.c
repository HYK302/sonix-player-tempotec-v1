#include "clocks.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/ipodbar.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/wheel.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/clock.h"
#include "src/system/device/power.h"
#include "src/system/pim/worldclock.h"

#define ROW_H 60
#define FACE 46
#define TEXT_X 60
#define CLOCKS_MAX 12
#define SECTION "clocks"

lv_obj_t *clocks_screen;

static lv_obj_t *cities_screen;
static lv_obj_t *list;
static int screen_w, list_h;
static int chosen_cities[CLOCKS_MAX];
static int count;
static int removing;

typedef struct {
	lv_obj_t *obj, *name, *day, *time;
	int hour, minute;
} row_t;

static row_t rows[CLOCKS_MAX + 2]; // here, the cities, and the one that adds

static void rebuild(void);

static void load(void) {
	char text[CLOCKS_MAX * 20];
	snprintf(text, sizeof(text), "%s", config_get(SECTION, "cities", ""));
	count = 0;
	char *save = NULL;
	for (char *id = strtok_r(text, ",", &save); id && count < CLOCKS_MAX; id = strtok_r(NULL, ",", &save)) {
		int city = worldclock_find(id);
		if (city >= 0) {
			chosen_cities[count++] = city;
		}
	}
}

static void store(void) {
	char text[CLOCKS_MAX * 20] = "";
	size_t used = 0;
	for (int i = 0; i < count && used < sizeof(text); i++) {
		used += (size_t)snprintf(text + used, sizeof(text) - used, "%s%s", i ? "," : "",
								 worldclock_city(chosen_cities[i])->id);
	}
	config_set(SECTION, "cities", text);
	config_save();
}

static void hand(lv_layer_t *layer, int cx, int cy, int turn, int length, int width, lv_color_t color) {
	lv_draw_line_dsc_t line;
	lv_draw_line_dsc_init(&line);
	line.color = color;
	line.width = width;
	line.round_start = line.round_end = 1;
	line.p1.x = cx;
	line.p1.y = cy;
	line.p2.x = cx + (lv_value_precise_t)length * lv_trigo_sin((int16_t)turn) / 32767;
	line.p2.y = cy - (lv_value_precise_t)length * lv_trigo_cos((int16_t)turn) / 32767;
	lv_draw_line(layer, &line);
}

static void row_draw_cb(lv_event_t *e) {
	lv_obj_t *obj = lv_event_get_target_obj(e);
	const row_t *row = lv_event_get_user_data(e);
	if (lv_obj_has_state(obj, WHEEL_CHOSEN)) {
		ipodmenu_draw_blue(e, lv_obj_get_width(obj), lv_obj_get_height(obj), false);
	}
	if (!row->time) {
		return;
	}
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t a;
	lv_obj_get_coords(obj, &a);
	bool night = row->hour < 6 || row->hour >= 18;
	lv_color_t ink = night ? lv_color_white() : lv_color_black();
	lv_draw_rect_dsc_t face;
	lv_draw_rect_dsc_init(&face);
	face.radius = LV_RADIUS_CIRCLE;
	face.bg_color = night ? lv_color_hex(0x26282c) : lv_color_white();
	face.border_color = lv_color_hex(0x8a9099);
	face.border_width = 2;
	lv_area_t box = {a.x1 + 6, a.y1 + (ROW_H - FACE) / 2, a.x1 + 6 + FACE - 1, a.y1 + (ROW_H - FACE) / 2 + FACE - 1};
	lv_draw_rect(layer, &face, &box);
	int cx = box.x1 + FACE / 2, cy = box.y1 + FACE / 2;
	for (int i = 0; i < 12; i++) {
		int out = FACE / 2 - 5;
		int x = cx + out * lv_trigo_sin((int16_t)(i * 30)) / 32767, y = cy - out * lv_trigo_cos((int16_t)(i * 30)) / 32767;
		lv_draw_rect_dsc_t dot;
		lv_draw_rect_dsc_init(&dot);
		dot.bg_color = ink;
		int half = i % 3 == 0 ? 1 : 0;
		lv_area_t at = {x - half, y - half, x, y};
		lv_draw_rect(layer, &dot, &at);
	}
	hand(layer, cx, cy, row->hour % 12 * 30 + row->minute / 2, FACE / 2 - 12, 3, ink);
	hand(layer, cx, cy, row->minute * 6, FACE / 2 - 7, 2, ink);
}

static void place(lv_obj_t *label, const char *text) {
	if (strcmp(lv_label_get_text(label), text) != 0) {
		lv_label_set_text(label, text);
	}
}

static void refresh(void) {
	time_t utc = time(NULL);
	struct tm here;
	localtime_r(&utc, &here);
	for (int i = 0; i <= count; i++) {
		row_t *row = &rows[i];
		struct tm there = here;
		if (i > 0) {
			time_t at = utc + worldclock_offset(worldclock_city(chosen_cities[i - 1]), utc) * 60;
			gmtime_r(&at, &there);
		}
		int apart = there.tm_year != here.tm_year ? there.tm_year - here.tm_year : there.tm_yday - here.tm_yday;
		place(row->day, tr(apart < 0 ? "yesterday" : apart > 0 ? "tomorrow" : "today"));
		char text[24];
		clock_format_hm(text, sizeof(text), there.tm_hour, there.tm_min);
		place(row->time, text);
		lv_obj_update_layout(row->time);
		lv_obj_set_width(row->name, lv_obj_get_width(row->obj) - TEXT_X - 6);
		lv_obj_align(row->time, LV_ALIGN_TOP_RIGHT, -5, 30);
		if (row->hour != there.tm_hour || row->minute != there.tm_min) {
			row->hour = there.tm_hour;
			row->minute = there.tm_min;
			lv_obj_invalidate(row->obj);
		}
	}
}

static void remove_cb(void *user) {
	(void)user;
	for (int i = removing; i < count - 1; i++) {
		chosen_cities[i] = chosen_cities[i + 1];
	}
	count--;
	store();
	rebuild();
}

static void row_clicked_cb(lv_event_t *e) {
	if (ipodmenu_is_swipe()) {
		return;
	}
	int index = (int)(intptr_t)lv_event_get_user_data(e);
	if (index > count) {
		if (count == CLOCKS_MAX) {
			gui_notify_popup("clocks_full");
		} else if (!clock_utc_offset_known()) {
			// Without it the player's clock could be anywhere's.
			gui_notify_popup_long("clocks_need_zone");
		} else {
			switch_screen(cities_screen);
		}
	} else if (index > 0) {
		removing = index - 1;
		confirm_show(worldclock_city(chosen_cities[removing])->name, "clocks_remove", "remove", remove_cb, NULL);
	}
}

static lv_obj_t *text_add(lv_obj_t *obj, const lv_font_t *font, int x, int y, uint32_t rgb) {
	lv_obj_t *label = lv_label_create(obj);
	lv_label_set_text(label, "");
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_style_text_color(label, lv_color_hex(rgb), 0);
	lv_obj_set_pos(label, x, y);
	return label;
}

static void rebuild(void) {
	lv_obj_clean(list);
	memset(rows, 0, sizeof(rows));
	int w = (count + 1) * ROW_H + 30 > list_h ? screen_w - THEME_IPOD_SCROLLBAR_W : screen_w;
	for (int i = 0; i <= count + 1; i++) {
		bool adds = i == count + 1;
		row_t *row = &rows[i];
		row->obj = lv_obj_create(list);
		lv_obj_remove_style_all(row->obj);
		lv_obj_set_pos(row->obj, 0, i * ROW_H);
		lv_obj_set_size(row->obj, w, adds ? 30 : ROW_H);
		lv_obj_set_scrollable(row->obj, false);
		lv_obj_set_event_bubble(row->obj, true);
		lv_obj_add_event_cb(row->obj, row_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
		lv_obj_add_event_cb(row->obj, row_draw_cb, LV_EVENT_DRAW_MAIN, row);
		if (adds) {
			row->name = text_add(row->obj, &font_ipod_row, 3, 0, 0x000000);
			lv_label_set_text(row->name, tr("clocks_add"));
			ipodbar_place(row->name, &font_ipod_row, 3, 21);
			break;
		}
		row->hour = -1;
		row->name = text_add(row->obj, &font_ipod_row, TEXT_X, 7, 0x000000);
		lv_label_set_long_mode(row->name, LV_LABEL_LONG_DOT);
		lv_obj_set_height(row->name, lv_font_get_line_height(&font_ipod_row));
		lv_label_set_text(row->name, i ? worldclock_city(chosen_cities[i - 1])->name : tr("clocks_here"));
		row->day = text_add(row->obj, &font_ipod_artist, TEXT_X, 33, 0x5a5f66);
		row->time = text_add(row->obj, &font_ipod_title, 0, 30, 0x000000);
	}
	refresh();
}

static void city_picked(int city) {
	if (count < CLOCKS_MAX) {
		chosen_cities[count++] = city;
		store();
		rebuild();
	}
	switcher_navigate_back();
}

static void timer_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == clocks_screen && !player_sheet_is_open() && power_screen_is_on()) {
		refresh();
	}
}

static void loading_cb(lv_event_t *e) {
	(void)e;
	refresh();
}

void clocks_init(gui_config_t *cfg) {
	clocks_screen = lv_obj_create(NULL);
	list = ipodmenu_plain_page(clocks_screen, "clocks");
	ipodmenu_scrollbar(list);
	player_sheet_attach_drag(list, true);
	screen_w = (int)cfg->screen_width;
	list_h = (int)cfg->screen_height - IPODBAR_H;
	load();
	rebuild();
	lv_obj_add_event_cb(clocks_screen, loading_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
	power_pause_in_standby(lv_timer_create(timer_cb, 1000, NULL));

	cities_screen = lv_obj_create(NULL);
	ipodmenu_t *menu = ipodmenu_build(cities_screen, "clocks_add");
	for (int i = 0; i < worldclock_count(); i++) {
		ipodmenu_add_text(menu, worldclock_city(i)->name, NULL, city_picked, i);
	}
}
