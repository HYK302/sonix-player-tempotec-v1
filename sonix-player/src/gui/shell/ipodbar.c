#include "ipodbar.h"

#include <stdio.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/ipodmarks.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/topbar.h"
#include "src/system/device/power.h"
#include "src/system/playback/device_state.h"

// Measured off pictures of the original laid over this 240x320.
#define BATTERY_X 212
#define PLAY_X 197
#define TITLE_X 4
#define RADIO_GAP 6
#define RADIO_STEP 17
#define RADIO_HOME_X 42
#define TITLE_MAX (PLAY_X - 2 * RADIO_STEP - RADIO_GAP - TITLE_X)
#define PAGES_MAX 48

#define TITLE_INK lv_color_hex(0x1a1a1a)
#define MARK_INK lv_color_hex(0x3c3f42)

#define SHADES 18
static const uint32_t BAR_ROWS[SHADES] = {0xf9f9f9, 0xf5f5f5, 0xf1f1f1, 0xedeeee, 0xe9e9e9, 0xe4e4e4,
										  0xdfdfdf, 0xd9d9d9, 0xd4d4d4, 0xcfcfcf, 0xcbcbcb, 0xc7c7c7,
										  0xc2c2c2, 0xbebebe, 0xbababa, 0xb6b6b6, 0xb1b1b2, 0x848a8e};

typedef struct {
	lv_obj_t *screen;
	char title[96];
	bool home;
} page_t;

static page_t pages[PAGES_MAX];
static int page_count;
static page_t *shown;
static lv_obj_t *cover;
static lv_obj_t *title_label;
static ipodmarks_t marks;

static page_t *page_of(const lv_obj_t *screen) {
	for (int i = 0; i < page_count; i++) {
		if (pages[i].screen == screen) {
			return &pages[i];
		}
	}
	return NULL;
}

static int bar_height(void) { return shown && shown->home ? IPODBAR_HOME_H : IPODBAR_H; }

void ipodbar_place(lv_obj_t *label, const lv_font_t *font, int x, int base) {
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_pos(label, x, base - (lv_font_get_line_height(font) - font->base_line));
}

static void bar_draw_cb(lv_event_t *e) {
	int h = bar_height();
	for (int y = 0; y < h; y++) {
		// The last row is the line under the bar; the rest run from light to dark.
		int i = y == h - 1 ? SHADES - 1 : y * (SHADES - 2) / (h - 2);
		ipodmarks_rect(e, 0, y, lv_obj_get_width(cover), 1, BAR_ROWS[i], LV_OPA_COVER);
	}
}

static void refresh(void) {
	if (!shown) {
		return;
	}
	ipodmarks_status_t status;
	ipodmarks_read(&status);
	device_state_t state;
	device_state_get(&state);
	status.loaded = state.live || state.current_file[0] != '\0';
	status.playing = state.status == AUDIO_STATUS_PLAYING;
	ipodmarks_set(&marks, &status);

	int x = RADIO_HOME_X;
	if (!shown->home) {
		lv_obj_update_layout(title_label);
		x = TITLE_X + lv_obj_get_width(title_label) + RADIO_GAP;
	}
	lv_obj_set_pos(marks.wifi, x, shown->home ? 2 : 3);
	lv_obj_set_pos(marks.bt, status.wifi_on ? x + RADIO_STEP : x, shown->home ? 2 : 3);
}

static void timer_cb(lv_timer_t *timer) {
	(void)timer;
	if (shown && shown->screen == lv_screen_active() && !player_sheet_is_open() && power_screen_is_on()) {
		refresh();
	}
}

static void title_show(void) {
	const lv_font_t *font = shown->home ? &font_ipod_head : &font_ipod_sub;
	lv_label_set_text(title_label, shown->title);
	lv_point_t size;
	lv_text_get_size(&size, shown->title, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	lv_obj_set_size(title_label, LV_MIN(size.x, TITLE_MAX), lv_font_get_line_height(font));
	ipodbar_place(title_label, font, TITLE_X, shown->home ? 14 : 15);
	lv_obj_set_y(marks.play, shown->home ? 3 : 4);
	lv_obj_set_y(marks.battery, shown->home ? 3 : 4);
	lv_obj_invalidate(cover);
}

static void tapped(void) {
	if (shown && !shown->home && shown->screen == lv_screen_active() && !player_sheet_is_open()) {
		switcher_navigate_back();
	}
}

static void screen_cb(lv_event_t *e) {
	page_t *page = lv_event_get_user_data(e);
	if (lv_event_get_code(e) == LV_EVENT_SCREEN_LOAD_START) {
		shown = page;
		title_show();
		refresh();
		topbar_show_cover(bar_height());
	} else if (shown == page) {
		shown = NULL;
		topbar_show_cover(0);
	}
}

static void build(void) {
	cover = topbar_cover();
	lv_obj_add_event_cb(cover, bar_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
	title_label = lv_label_create(cover);
	lv_label_set_long_mode(title_label, LV_LABEL_LONG_DOT);
	lv_obj_set_style_text_color(title_label, TITLE_INK, 0);
	ipodmarks_build(&marks, cover, MARK_INK, true);
	lv_obj_set_pos(marks.play, PLAY_X, 3);
	lv_obj_set_pos(marks.battery, BATTERY_X, 3);
	topbar_on_tap(tapped);
	power_pause_in_standby(lv_timer_create(timer_cb, 1000, NULL));
}

void ipodbar_attach(lv_obj_t *screen, const char *title, bool home) {
	if (page_count == PAGES_MAX || page_of(screen)) {
		return;
	}
	if (!cover) {
		build();
	}
	page_t *page = &pages[page_count++];
	page->screen = screen;
	page->home = home;
	snprintf(page->title, sizeof(page->title), "%s", title);
	switcher_no_chevron(screen); // the bar itself is the way back
	lv_obj_add_event_cb(screen, screen_cb, LV_EVENT_SCREEN_LOAD_START, page);
	lv_obj_add_event_cb(screen, screen_cb, LV_EVENT_SCREEN_UNLOAD_START, page);
}

void ipodbar_set_title(lv_obj_t *screen, const char *title) {
	page_t *page = page_of(screen);
	if (!page) {
		return;
	}
	snprintf(page->title, sizeof(page->title), "%s", title);
	if (page == shown) {
		title_show();
		refresh();
	}
}
