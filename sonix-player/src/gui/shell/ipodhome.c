#include "ipodhome.h"

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/cardmedia.h"
#include "src/gui/library/medialist.h"
#include "src/gui/library/music.h"
#include "src/gui/nowplaying/coverflow.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/settings/settings.h"
#include "src/gui/shell/ipodmarks.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/morepage.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/topbar.h"
#include "src/gui/shell/wheel.h"
#include "src/gui/streaming/streampage.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"
#include "src/system/playback/device_state.h"

// Measured off a picture of the original's menu laid over this 240x320, where a
// row is 31 2/3 pixels.
#define BAR_H 18
#define TITLE_X 4
#define TEXT_X 3
#define TEXT_BASE 22 // the baseline, from the top of a row
#define TITLE_BASE 14
#define BATTERY_X 212
#define PLAY_X 197
#define MARK_Y 3
#define RADIO_X 42
#define BLUE_H 30 // the blue bar, a little short of its row
#define CHEVRON_X 228
#define CHEVRON_H 13

#define TITLE_INK lv_color_hex(0x1a1a1a)
#define MARK_INK lv_color_hex(0x3c3f42)
#define CHEVRON_RGB 0xebfafc

static const uint32_t BAR_ROWS[BAR_H] = {0xf9f9f9, 0xf5f5f5, 0xf1f1f1, 0xedeeee, 0xe9e9e9, 0xe4e4e4,
										 0xdfdfdf, 0xd9d9d9, 0xd4d4d4, 0xcfcfcf, 0xcbcbcb, 0xc7c7c7,
										 0xc2c2c2, 0xbebebe, 0xbababa, 0xb6b6b6, 0xb1b1b2, 0x848a8e};
// The blue bar, as the picture has it: eighteen rows for a row of the menu.
static const uint32_t BLUE[18] = {0x96afc9, 0x729bc9, 0x6e9dd4, 0x6d9ad0, 0x6a95cd, 0x6691cf,
								  0x648dcc, 0x6288c9, 0x6084ca, 0x5c80c7, 0x597bc5, 0x5779c3,
								  0x5474c1, 0x5371c2, 0x516fc1, 0x4f6cc0, 0x4c6abd, 0x4b6bac};

typedef struct {
	const char *label;
	void (*action)(void);
	bool leads; // to another menu, which the chevron says
	lv_obj_t *row;
} entry_t;

static void open_music(void) { switch_screen(music_screen); }
static void open_videos(void) { cardmedia_open(CARDMEDIA_VIDEOS); }
static void open_photos(void) { cardmedia_open(CARDMEDIA_PHOTOS); }
static void open_radio(void) { switch_screen(stream_screen); }
static void open_extras(void) { switch_screen(morepage_screen); }
static void open_settings(void) { switch_screen(settings_screen); }
static void open_shuffle(void) {
	if (!medialist_shuffle_all()) {
		gui_notify_popup("library_empty_note");
	}
}
static void open_player(void) { switch_screen(player_screen); }

static entry_t entries[] = {
	{"music", open_music, true, NULL},
	{"videos", open_videos, true, NULL},
	{"photos", open_photos, true, NULL},
	// The original's Podcasts.
	{"radio", open_radio, true, NULL},
	{"extras", open_extras, true, NULL},
	{"settings", open_settings, true, NULL},
	{"shuffle_songs", open_shuffle, false, NULL},
	// Only while there is something to go to, as on the original.
	{"keymap_player", open_player, true, NULL},
};
#define ENTRY_COUNT (sizeof(entries) / sizeof(entries[0]))
#define ENTRY_PLAYER (ENTRY_COUNT - 1)

static ipodmarks_t marks;
static lv_obj_t *cover; // the title bar, over the status bar's own content

static int row_top(int index) { return index ? (95 * index + 3) / 3 : 0; }

static void row_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active() || coverflow_drag_active()) {
		return; // a swipe across the row, not a tap on it
	}
	const entry_t *entry = lv_event_get_user_data(e);
	entry->action();
}

static uint32_t between(uint32_t a, uint32_t b, int part, int whole) {
	uint32_t out = 0;
	for (int shift = 16; shift >= 0; shift -= 8) {
		int from = (int)(a >> shift & 255), to = (int)(b >> shift & 255);
		out |= (uint32_t)(from + (to - from) * part / whole) << shift;
	}
	return out;
}

static void row_draw_cb(lv_event_t *e) {
	const entry_t *entry = lv_event_get_user_data(e);
	lv_obj_t *row = lv_event_get_target_obj(e);
	if (!lv_obj_has_state(row, WHEEL_CHOSEN)) {
		return;
	}
	int w = lv_obj_get_width(row), h = BLUE_H;
	int last = (int)(sizeof(BLUE) / sizeof(BLUE[0])) - 1;
	for (int y = 0; y < h; y++) {
		int at = y * last * 64 / (h - 1);
		int i = LV_MIN(at / 64, last - 1);
		ipodmarks_rect(e, 0, y, w, 1, between(BLUE[i], BLUE[i + 1], at - i * 64, 64), LV_OPA_COVER);
	}
	if (!entry->leads) {
		return;
	}
	// Each pixel row of the chevron is three long and a fraction along.
	for (int y = 0; y < CHEVRON_H; y++) {
		int along = LV_MIN(y, CHEVRON_H - 1 - y) * 180; // in 256ths of a pixel
		int x = CHEVRON_X + along / 256, part = along % 256, top = (h - CHEVRON_H) / 2 + y;
		ipodmarks_rect(e, x, top, 1, 1, CHEVRON_RGB, (lv_opa_t)(255 - part));
		ipodmarks_rect(e, x + 1, top, 2, 1, CHEVRON_RGB, LV_OPA_COVER);
		ipodmarks_rect(e, x + 3, top, 1, 1, CHEVRON_RGB, (lv_opa_t)part);
	}
}

static void bar_draw_cb(lv_event_t *e) {
	for (int y = 0; y < BAR_H; y++) {
		ipodmarks_rect(e, 0, y, lv_obj_get_width(cover), 1, BAR_ROWS[y], LV_OPA_COVER);
	}
}

static void place_on(lv_obj_t *label, const lv_font_t *font, int x, int base) {
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_pos(label, x, base - (lv_font_get_line_height(font) - font->base_line));
}

static void refresh(void) {
	ipodmarks_status_t status;
	ipodmarks_read(&status);
	device_state_t state;
	device_state_get(&state);
	status.loaded = state.live || state.current_file[0] != '\0';
	status.playing = state.status == AUDIO_STATUS_PLAYING;
	ipodmarks_set(&marks, &status);
	lv_obj_set_pos(marks.wifi, RADIO_X, 2);
	lv_obj_set_pos(marks.bt, status.wifi_on ? RADIO_X + 17 : RADIO_X, 2);
	if (lv_obj_is_hidden(entries[ENTRY_PLAYER].row) != !status.loaded) {
		lv_obj_set_hidden(entries[ENTRY_PLAYER].row, !status.loaded);
	}
}

static void timer_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == main_menu_screen && !player_sheet_is_open() && power_screen_is_on()) {
		refresh();
	}
}

static void screen_cb(lv_event_t *e) {
	bool in = lv_event_get_code(e) == LV_EVENT_SCREEN_LOAD_START;
	if (in) {
		refresh();
	}
	topbar_show_cover(in ? BAR_H : 0);
}

static void row_build(lv_obj_t *list, entry_t *entry, int index) {
	lv_obj_t *row = lv_obj_create(list);
	lv_obj_remove_style_all(row);
	entry->row = row;
	lv_obj_set_pos(row, 0, row_top(index));
	lv_obj_set_size(row, lv_pct(100), row_top(index + 1) - row_top(index));
	lv_obj_set_scrollable(row, false);
	lv_obj_set_event_bubble(row, true);
	lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_CLICKED, entry);
	lv_obj_add_event_cb(row, row_draw_cb, LV_EVENT_DRAW_MAIN, entry);

	lv_obj_t *label = lv_label_create(row);
	lv_label_set_text(label, tr(entry->label));
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	lv_obj_set_size(label, CHEVRON_X - 8 - TEXT_X, lv_font_get_line_height(&font_ipod_menu));
	lv_obj_set_style_text_color(label, lv_color_black(), 0);
	place_on(label, &font_ipod_menu, TEXT_X, TEXT_BASE);
}

void ipodhome_init(gui_config_t *cfg) {
	lv_obj_set_style_bg_color(main_menu_screen, lv_color_white(), 0);
	lv_obj_set_style_bg_opa(main_menu_screen, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(main_menu_screen, false);

	lv_obj_t *list = lv_obj_create(main_menu_screen);
	lv_obj_remove_style_all(list);
	lv_obj_set_pos(list, 0, BAR_H);
	lv_obj_set_size(list, cfg->screen_width, cfg->screen_height - BAR_H);
	lv_obj_set_scrollable(list, false);
	lv_obj_set_event_bubble(list, true);
	for (size_t i = 0; i < ENTRY_COUNT; i++) {
		row_build(list, &entries[i], (int)i);
	}
	// Cover Flow, pulled up from the bottom edge as from the tiled menu.
	coverflow_attach_edge(list, cfg);

	cover = topbar_cover();
	lv_obj_add_event_cb(cover, bar_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
	lv_obj_t *title = lv_label_create(cover);
	lv_label_set_text(title, "iPod");
	lv_obj_set_style_text_color(title, TITLE_INK, 0);
	place_on(title, &font_ipod_head, TITLE_X, TITLE_BASE);
	ipodmarks_build(&marks, cover, MARK_INK, true);
	lv_obj_set_pos(marks.play, PLAY_X, MARK_Y);
	lv_obj_set_pos(marks.battery, BATTERY_X, MARK_Y);

	refresh();
	lv_obj_add_event_cb(main_menu_screen, screen_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
	lv_obj_add_event_cb(main_menu_screen, screen_cb, LV_EVENT_SCREEN_UNLOAD_START, NULL);
	power_pause_in_standby(lv_timer_create(timer_cb, 1000, NULL));
}
