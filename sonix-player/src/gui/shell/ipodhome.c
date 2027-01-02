#include "ipodhome.h"

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/cardmedia.h"
#include "src/gui/library/medialist.h"
#include "src/gui/library/music.h"
#include "src/gui/shell/ipodmenus.h"
#include "src/gui/nowplaying/coverflow.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/settings/settings.h"
#include "src/gui/shell/ipodbar.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/morepage.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/wheel.h"
#include "src/gui/streaming/streampage.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"
#include "src/system/playback/device_state.h"

// Measured off a picture of the original's menu laid over this 240x320, where a
// row is 31 2/3 pixels.
#define BAR_H IPODBAR_HOME_H
#define TEXT_X 3
#define TEXT_BASE 22 // the baseline, from the top of a row
#define BLUE_H 30	 // the blue bar, a little short of its row
#define CHEVRON_ROOM 20

typedef struct {
	const char *label;
	void (*action)(void);
	bool leads; // to another menu, which the chevron says
	lv_obj_t *row;
} entry_t;

static void open_music(void) { switch_screen(music_screen); }
static void open_videos(void) { switch_screen(ipodmenus_videos()); }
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

static int row_top(int index) { return index ? (95 * index + 3) / 3 : 0; }

static void row_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active() || coverflow_drag_active()) {
		return; // a swipe across the row, not a tap on it
	}
	const entry_t *entry = lv_event_get_user_data(e);
	entry->action();
}

static void row_draw_cb(lv_event_t *e) {
	const entry_t *entry = lv_event_get_user_data(e);
	lv_obj_t *row = lv_event_get_target_obj(e);
	if (!lv_obj_has_state(row, WHEEL_CHOSEN)) {
		return;
	}
	ipodmenu_draw_blue(e, lv_obj_get_width(row), BLUE_H, entry->leads);
}

static void refresh(void) {
	device_state_t state;
	device_state_get(&state);
	bool loaded = state.live || state.current_file[0] != '\0';
	if (lv_obj_is_hidden(entries[ENTRY_PLAYER].row) != !loaded) {
		lv_obj_set_hidden(entries[ENTRY_PLAYER].row, !loaded);
	}
}

static void timer_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == main_menu_screen && !player_sheet_is_open() && power_screen_is_on()) {
		refresh();
	}
}

static void screen_cb(lv_event_t *e) {
	(void)e;
	refresh();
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
	lv_obj_set_size(label, lv_display_get_horizontal_resolution(lv_display_get_default()) - CHEVRON_ROOM - TEXT_X,
					 lv_font_get_line_height(&font_ipod_menu));
	lv_obj_set_style_text_color(label, lv_color_black(), 0);
	ipodbar_place(label, &font_ipod_menu, TEXT_X, TEXT_BASE);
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

	ipodbar_attach(main_menu_screen, "iPod", true);
	refresh();
	lv_obj_add_event_cb(main_menu_screen, screen_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
	power_pause_in_standby(lv_timer_create(timer_cb, 1000, NULL));
}
