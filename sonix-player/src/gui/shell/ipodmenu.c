#include "ipodmenu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/coverflow.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/ipodbar.h"
#include "src/gui/shell/ipodmarks.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/wheel.h"
#include "src/system/core/lang.h"

// Measured off pictures of the original's menus laid over this 240x320.
#define ROW_H 30
#define TEXT_X 3
#define TEXT_BASE 21
#define VALUE_RIGHT 5
#define CHEVRON_RIGHT 12 // from its left edge to the right end of the row
#define CHEVRON_H 13
#define CHEVRON_RGB 0xebfafc
#define VALUE_INK lv_color_hex(0x2a62a0)

// The blue bar: eighteen shades from top to bottom.
#define SHADES 18
static const uint32_t BLUE[SHADES] = {0x96afc9, 0x729bc9, 0x6e9dd4, 0x6d9ad0, 0x6a95cd, 0x6691cf,
									  0x648dcc, 0x6288c9, 0x6084ca, 0x5c80c7, 0x597bc5, 0x5779c3,
									  0x5474c1, 0x5371c2, 0x516fc1, 0x4f6cc0, 0x4c6abd, 0x4b6bac};

typedef struct {
	lv_obj_t *obj;
	lv_obj_t *name;
	lv_obj_t *value; // NULL for a row without one
	const ipodmenu_item_t *item; // NULL for a row of the user's own words
	void (*pick)(int id);
	int id;
	bool chevron;
} row_t;

struct ipodmenu {
	lv_obj_t *screen;
	lv_obj_t *list;
	lv_obj_t *head;
	lv_obj_t *note;
	row_t **rows;
	int count, room;
};

static uint32_t between(uint32_t a, uint32_t b, int part, int whole) {
	uint32_t out = 0;
	for (int shift = 16; shift >= 0; shift -= 8) {
		int from = (int)(a >> shift & 255), to = (int)(b >> shift & 255);
		out |= (uint32_t)(from + (to - from) * part / whole) << shift;
	}
	return out;
}

void ipodmenu_draw_blue(lv_event_t *e, int w, int h, bool chevron) {
	for (int y = 0; y < h; y++) {
		int at = y * (SHADES - 1) * 64 / (h - 1);
		int i = LV_MIN(at / 64, SHADES - 2);
		ipodmarks_rect(e, 0, y, w, 1, between(BLUE[i], BLUE[i + 1], at - i * 64, 64), LV_OPA_COVER);
	}
	// Each pixel row of the chevron is three long and a fraction along.
	for (int y = 0; chevron && y < CHEVRON_H; y++) {
		int along = LV_MIN(y, CHEVRON_H - 1 - y) * 180; // in 256ths of a pixel
		int x = w - CHEVRON_RIGHT + along / 256, part = along % 256, top = (h - CHEVRON_H) / 2 + y;
		ipodmarks_rect(e, x, top, 1, 1, CHEVRON_RGB, (lv_opa_t)(255 - part));
		ipodmarks_rect(e, x + 1, top, 2, 1, CHEVRON_RGB, LV_OPA_COVER);
		ipodmarks_rect(e, x + 3, top, 1, 1, CHEVRON_RGB, (lv_opa_t)part);
	}
}

bool ipodmenu_is_swipe(void) {
	return player_sheet_drag_active() || switcher_back_drag_active() || coverflow_drag_active();
}

void ipodmenu_scrollbar(lv_obj_t *obj) {
	lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_AUTO);
	lv_obj_set_scroll_dir(obj, LV_DIR_VER);
	theme_add_scrollbar(obj);
}

static void row_draw_cb(lv_event_t *e) {
	const row_t *row = lv_event_get_user_data(e);
	lv_obj_t *obj = lv_event_get_target_obj(e);
	if (lv_obj_has_state(obj, WHEEL_CHOSEN)) {
		ipodmenu_draw_blue(e, lv_obj_get_width(obj), lv_obj_get_height(obj), row->chevron);
	}
}

static void row_clicked_cb(lv_event_t *e) {
	if (ipodmenu_is_swipe()) {
		return;
	}
	ipodmenu_t *menu = lv_event_get_user_data(e);
	lv_obj_t *obj = lv_event_get_current_target_obj(e);
	for (int i = 0; i < menu->count; i++) {
		row_t *row = menu->rows[i];
		if (row->obj != obj) {
			continue;
		}
		const ipodmenu_item_t *item = row->item;
		if (!item) {
			if (row->pick) {
				row->pick(row->id); // may take the rows away
			}
			return;
		}
		if (item->action) {
			item->action();
		} else {
			lv_obj_t *page = item->page ? *item->page : item->page_of ? item->page_of() : NULL;
			if (page) {
				switch_screen(page);
			}
		}
		ipodmenu_refresh(menu);
		return;
	}
}

// Names give way to the value beside them, and both to the scrollbar.
static void row_fit(const row_t *row, int w) {
	int right = w - (row->chevron ? CHEVRON_RIGHT + 4 : VALUE_RIGHT);
	if (row->value) {
		lv_point_t size;
		lv_text_get_size(&size, lv_label_get_text(row->value), &font_ipod_sub, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		int value_w = LV_MIN(size.x, w * 6 / 10);
		lv_obj_set_width(row->value, value_w);
		ipodbar_place(row->value, &font_ipod_sub, w - VALUE_RIGHT - value_w, TEXT_BASE - 1);
		right = w - VALUE_RIGHT - value_w - 6;
	}
	lv_obj_set_width(row->name, right - TEXT_X);
}

static int rows_width(const ipodmenu_t *menu, int seen) {
	bool scrolls = seen * ROW_H > lv_obj_get_style_height(menu->list, 0);
	return lv_obj_get_style_width(menu->list, 0) - (scrolls ? THEME_IPOD_SCROLLBAR_W : 0);
}

static void arrange(ipodmenu_t *menu) {
	int seen = 0;
	for (int i = 0; i < menu->count; i++) {
		seen += !lv_obj_is_hidden(menu->rows[i]->obj);
	}
	int w = rows_width(menu, seen);
	int y = 0;
	for (int i = 0; i < menu->count; i++) {
		row_t *row = menu->rows[i];
		if (lv_obj_is_hidden(row->obj)) {
			continue;
		}
		lv_obj_set_pos(row->obj, 0, y);
		lv_obj_set_width(row->obj, w);
		row_fit(row, w);
		y += ROW_H;
	}
}

void ipodmenu_refresh(ipodmenu_t *menu) {
	for (int i = 0; i < menu->count; i++) {
		row_t *row = menu->rows[i];
		if (!row->item) {
			continue;
		}
		bool shown = !row->item->shown || row->item->shown();
		if (lv_obj_is_hidden(row->obj) == shown) {
			lv_obj_set_hidden(row->obj, !shown);
		}
		if (row->item->value) {
			const char *text = row->item->value();
			if (strcmp(lv_label_get_text(row->value), text) != 0) {
				lv_label_set_text(row->value, text);
			}
		}
	}
	arrange(menu);
}

static row_t *row_add(ipodmenu_t *menu, const char *text, const char *value) {
	if (menu->count == menu->room) {
		int room = menu->room ? menu->room * 2 : 16;
		row_t **grown = realloc(menu->rows, (size_t)room * sizeof(*grown));
		if (!grown) {
			return NULL;
		}
		menu->rows = grown;
		menu->room = room;
	}
	row_t *row = calloc(1, sizeof(*row));
	if (!row) {
		return NULL;
	}
	menu->rows[menu->count++] = row;
	row->obj = lv_obj_create(menu->list);
	lv_obj_remove_style_all(row->obj);
	lv_obj_set_size(row->obj, lv_pct(100), ROW_H);
	lv_obj_set_scrollable(row->obj, false);
	lv_obj_set_event_bubble(row->obj, true);
	lv_obj_add_event_cb(row->obj, row_draw_cb, LV_EVENT_DRAW_MAIN, row);

	row->name = lv_label_create(row->obj);
	lv_label_set_long_mode(row->name, LV_LABEL_LONG_DOT);
	lv_label_set_text(row->name, text);
	lv_obj_set_height(row->name, lv_font_get_line_height(&font_ipod_row));
	lv_obj_set_style_text_color(row->name, lv_color_black(), 0);
	ipodbar_place(row->name, &font_ipod_row, TEXT_X, TEXT_BASE);

	if (!value) {
		return row;
	}
	row->value = lv_label_create(row->obj);
	lv_label_set_long_mode(row->value, LV_LABEL_LONG_DOT);
	lv_label_set_text(row->value, value);
	lv_obj_set_height(row->value, lv_font_get_line_height(&font_ipod_sub));
	lv_obj_set_style_text_font(row->value, &font_ipod_sub, 0);
	lv_obj_set_style_text_color(row->value, VALUE_INK, 0);
	return row;
}

void ipodmenu_add_items(ipodmenu_t *menu, const ipodmenu_item_t *items, int count) {
	for (int i = 0; i < count; i++) {
		row_t *row = row_add(menu, tr(items[i].label), items[i].value ? "" : NULL);
		if (!row) {
			break;
		}
		row->item = &items[i];
		row->chevron = !items[i].value && !items[i].at_once;
		lv_obj_add_event_cb(row->obj, row_clicked_cb, LV_EVENT_CLICKED, menu);
	}
	ipodmenu_refresh(menu);
}

void ipodmenu_add_text(ipodmenu_t *menu, const char *text, const char *value, void (*pick)(int id), int id) {
	row_t *row = row_add(menu, text, value);
	if (!row) {
		return;
	}
	row->pick = pick;
	row->id = id;
	row->chevron = pick && !value;
	// A row that only says something still takes the blue bar, to scroll by.
	lv_obj_add_event_cb(row->obj, row_clicked_cb, LV_EVENT_CLICKED, menu);

	// The others stay as they are, but for the one row that brings the scrollbar.
	int w = rows_width(menu, menu->count);
	if (w != rows_width(menu, menu->count - 1)) {
		arrange(menu);
		return;
	}
	lv_obj_set_pos(row->obj, 0, (menu->count - 1) * ROW_H);
	lv_obj_set_width(row->obj, w);
	row_fit(row, w);
}

void ipodmenu_clear(ipodmenu_t *menu) {
	for (int i = 0; i < menu->count; i++) {
		// A row is often taken away by its own tap.
		lv_obj_remove_event_cb(menu->rows[i]->obj, row_draw_cb);
		lv_obj_set_hidden(menu->rows[i]->obj, true);
		lv_obj_delete_async(menu->rows[i]->obj);
		free(menu->rows[i]);
	}
	menu->count = 0;
	lv_obj_scroll_to_y(menu->list, 0, LV_ANIM_OFF);
}

void ipodmenu_set_note(ipodmenu_t *menu, const char *text) {
	if (text) {
		lv_label_set_text(menu->note, text);
	}
	lv_obj_set_hidden(menu->note, text == NULL);
}

void ipodmenu_set_title(ipodmenu_t *menu, const char *text) { ipodbar_set_title(menu->screen, text); }

lv_obj_t *ipodmenu_head(ipodmenu_t *menu, int height) {
	int w = lv_obj_get_style_width(menu->list, 0);
	int all = lv_display_get_vertical_resolution(lv_display_get_default()) - IPODBAR_H;
	if (!menu->head) {
		menu->head = lv_obj_create(menu->screen);
		lv_obj_remove_style_all(menu->head);
		lv_obj_set_scrollable(menu->head, false);
		lv_obj_set_event_bubble(menu->head, true);
	}
	lv_obj_set_pos(menu->head, 0, IPODBAR_H);
	lv_obj_set_size(menu->head, w, height);
	lv_obj_set_pos(menu->list, 0, IPODBAR_H + height);
	lv_obj_set_height(menu->list, all - height);
	arrange(menu);
	return menu->head;
}

static void page_dress(lv_obj_t *screen, const char *title) {
	lv_obj_set_style_bg_color(screen, lv_color_white(), 0);
	lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(screen, false);
	ipodbar_attach(screen, tr(title), false);
}

lv_obj_t *ipodmenu_plain_page(lv_obj_t *screen, const char *title) {
	page_dress(screen, title);
	lv_display_t *display = lv_display_get_default();
	lv_obj_t *body = lv_obj_create(screen);
	lv_obj_remove_style_all(body);
	lv_obj_set_pos(body, 0, IPODBAR_H);
	lv_obj_set_size(body, lv_display_get_horizontal_resolution(display),
					lv_display_get_vertical_resolution(display) - IPODBAR_H);
	lv_obj_set_event_bubble(body, true);
	switcher_attach_back_gesture(screen);
	switcher_attach_back_gesture(body);
	return body;
}

static void loading_cb(lv_event_t *e) { ipodmenu_refresh(lv_event_get_user_data(e)); }

ipodmenu_t *ipodmenu_build(lv_obj_t *screen, const char *title) {
	ipodmenu_t *menu = calloc(1, sizeof(*menu));
	if (!menu) {
		abort(); // the interface is being built, and there is none without it
	}
	menu->screen = screen;
	menu->list = ipodmenu_plain_page(screen, title);
	ipodmenu_scrollbar(menu->list);
	switcher_mark_fresh_start(menu->list);
	player_sheet_attach_drag(menu->list, true);

	menu->note = lv_label_create(screen);
	lv_label_set_long_mode(menu->note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(menu->note, lv_pct(84));
	lv_obj_set_style_text_align(menu->note, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_font(menu->note, &font_ipod_artist, 0);
	lv_obj_set_style_text_color(menu->note, lv_color_hex(0x5a5f66), 0);
	lv_obj_align(menu->note, LV_ALIGN_CENTER, 0, IPODBAR_H / 2);
	lv_obj_set_hidden(menu->note, true);

	lv_obj_add_event_cb(screen, loading_cb, LV_EVENT_SCREEN_LOAD_START, menu);
	return menu;
}
