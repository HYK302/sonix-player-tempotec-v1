// The menu over Now Playing on the real playermenu.c: pulled down and let go too
// early, pulled all the way, walked with the keys, tapped, pushed back up, and
// what each row tells the player and when.

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "lvgl/lvgl.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/playermenu.h"
#include "src/system/core/lang.h"

#define W 240
#define H 320
#define TOP 22
#define ROW_H 30

const char *tr(const char *key) { return key; }
lv_font_t font_ui_14;

static uint32_t framebuffer[W * H];
static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px) {
	(void)area;
	(void)px;
	lv_display_flush_ready(disp);
}

static int finger_y, picks, last_pick = -1;
static lv_indev_state_t finger = LV_INDEV_STATE_RELEASED;
static lv_indev_t *indev;
static bool song_goes_in = true;
static lv_obj_t *veil;

static void read_cb(lv_indev_t *dev, lv_indev_data_t *data) {
	(void)dev;
	data->point.x = W / 2;
	data->point.y = finger_y;
	data->state = finger;
}

static void touch(int y, bool down) {
	finger_y = y;
	finger = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
	lv_tick_inc(20);
	lv_indev_read(indev);
}

static void run_for(int ms) {
	for (; ms > 0; ms -= 10) {
		lv_tick_inc(10);
		lv_timer_handler();
	}
}

static bool pick_cb(playermenu_item_t item) {
	picks++;
	last_pick = item;
	// Album and artist open a page, and by then nothing may be left over it.
	assert(item == PLAYERMENU_ON_THE_GO || lv_obj_is_hidden(veil));
	return song_goes_in;
}

static void expect_gone(int wanted_picks) {
	run_for(900);
	assert(!playermenu_is_open() && lv_obj_is_hidden(veil));
	assert(picks == wanted_picks);
	picks = 0;
}

int main(void) {
	font_ui_14 = font_ipod_row = lv_font_montserrat_14;
	lv_init();
	lv_display_t *disp = lv_display_create(W, H);
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(disp, framebuffer, NULL, sizeof(framebuffer), LV_DISPLAY_RENDER_MODE_DIRECT);
	lv_display_set_flush_cb(disp, flush_cb);
	indev = lv_indev_create();
	lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(indev, read_cb);

	lv_obj_t *page = lv_screen_active();
	playermenu_init(page, TOP, pick_cb);
	veil = lv_obj_get_child(page, 0);
	lv_obj_t *sheet = lv_obj_get_child(veil, 0);
	assert(lv_obj_get_child_count(sheet) == 4);
	static const char *const names[] = {"on_the_go_add", "browse_album", "browse_artist", "cancel"};
	for (int i = 0; i < 4; i++) {
		lv_obj_t *row = lv_obj_get_child(sheet, i);
		assert(strcmp(lv_label_get_text(lv_obj_get_child(row, 0)), names[i]) == 0);
	}
	assert(!playermenu_is_open() && lv_obj_is_hidden(veil));

	// A short pull goes back where it came from.
	playermenu_drag_begin();
	playermenu_drag_update(10);
	assert(!lv_obj_is_hidden(veil));
	playermenu_drag_end();
	expect_gone(0);

	// A long one stays, under the title bar, the first row chosen.
	playermenu_drag_begin();
	playermenu_drag_update(60);
	lv_obj_update_layout(page);
	assert(lv_obj_get_y(sheet) == 60 - 4 * ROW_H);
	playermenu_drag_end();
	run_for(400);
	lv_area_t a;
	lv_obj_get_coords(sheet, &a);
	assert(playermenu_is_open() && a.y1 == TOP && a.y2 == TOP + 4 * ROW_H - 1);

	// On-The-Go: told at once, and the menu goes by itself. Twice is once.
	playermenu_turn(false);
	playermenu_select();
	assert(picks == 1 && last_pick == PLAYERMENU_ON_THE_GO);
	playermenu_select();
	expect_gone(1);
	song_goes_in = false;
	playermenu_open();
	run_for(400);
	playermenu_select();
	expect_gone(1);
	song_goes_in = true;

	// Album and artist: told once the menu has gone. Cancel tells nobody, and the
	// choice stops at the last row.
	for (int row = PLAYERMENU_ALBUM; row < PLAYERMENU_COUNT; row++) {
		playermenu_open();
		run_for(400);
		for (int i = 0; i < (row == PLAYERMENU_CANCEL ? 9 : row); i++) {
			playermenu_turn(true);
		}
		playermenu_select();
		assert(picks == 0);
		expect_gone(row == PLAYERMENU_CANCEL ? 0 : 1);
		assert(row == PLAYERMENU_CANCEL || last_pick == row);
	}

	// A finger: on a row, beside the rows, and pushing the whole thing back up.
	playermenu_open();
	run_for(400);
	touch(TOP + 2 * ROW_H + 15, true);
	touch(TOP + 2 * ROW_H + 15, false);
	expect_gone(1);
	assert(last_pick == PLAYERMENU_ARTIST);
	playermenu_open();
	run_for(400);
	touch(280, true);
	touch(280, false);
	expect_gone(0);
	playermenu_open();
	run_for(400);
	for (int y = 130; y >= 70; y -= 10) {
		touch(y, true);
	}
	touch(70, false);
	expect_gone(0);

	// The player going away takes it along, and what was waiting with it.
	playermenu_open();
	run_for(400);
	playermenu_turn(true);
	playermenu_select();
	playermenu_close(false);
	expect_gone(0);

	puts("PASS playermenu: pulled, walked, tapped and put away");
	return 0;
}
