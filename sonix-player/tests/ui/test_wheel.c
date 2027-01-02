// The keys as the iPod's wheel (wheel.c) on the real library lists: one row at a
// time to the end of two hundred and back, always in sight, songs and records,
// though only a dozen row objects stand behind them.
#define main albumgrid_main
#include "test_albumgrid_ui.c"
#undef main

#include "src/gui/shell/wheel.h"

#define ROWS 200

static void run_for(int ms) {
	for (; ms > 0; ms -= 20) {
		lv_tick_inc(20);
		lv_timer_handler();
	}
}

static const char *first_label(lv_obj_t *obj) {
	for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
		lv_obj_t *child = lv_obj_get_child(obj, (int32_t)i);
		if (lv_obj_is_hidden(child)) {
			continue;
		}
		const char *text = lv_obj_check_type(child, &lv_label_class) ? lv_label_get_text(child) : first_label(child);
		if (text) {
			return text;
		}
	}
	return NULL;
}

static int chosen_row(void) {
	lv_obj_t *row = wheel_chosen();
	assert(row);
	lv_area_t a;
	lv_obj_get_coords(row, &a);
	assert(a.y1 >= 0 && a.y2 < H);
	const char *text = first_label(row);
	int number = 0;
	assert(text && sscanf(text, "Album %d", &number) == 1);
	return number;
}

static void turn(bool down) {
	assert(wheel_turn(down));
	run_for(240); // longer than a held key's repeat: each is a turn of its own
}

int main(void) {
	char dir[] = "/tmp/sonix-wheel-XXXXXX";
	assert(mkdtemp(dir));
	char path[256];
	snprintf(path, sizeof(path), "%s/device_config.ini", dir);
	config_init(path);
	init_fonts();
	theme_init();
	lv_init();
	lv_display_t *disp = lv_display_create(W, H);
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(disp, framebuffer, NULL, sizeof(framebuffer), LV_DISPLAY_RENDER_MODE_DIRECT);
	lv_display_set_flush_cb(disp, flush_cb);
	gui_config_t cfg = {.screen_width = W, .screen_height = H, .padding = 6, .top_bar_height = 24, .sd_root_path = dir};
	fake_album_count = ROWS;
	medialist_screen = lv_obj_create(NULL);
	medialist_tracks_screen = lv_obj_create(NULL);
	medialist_albums_screen = lv_obj_create(NULL);
	medialist_init(&cfg);
	wheel_init();

	for (int songs = 0; songs < 2; songs++) {
		medialist_open("all", songs ? LIBRARY_LIST_TRACKS : LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_NONE, NULL);
		wheel_page_shown(lv_screen_active(), true);
		run_for(300);
		int at = chosen_row();
		assert(at == 1);
		for (; at < ROWS; at++) {
			turn(true);
			assert(chosen_row() == at + 1);
		}
		turn(true);
		assert(chosen_row() == ROWS);
		for (; at > 1; at--) {
			turn(false);
			assert(chosen_row() == at - 1);
		}
		turn(false);
		assert(chosen_row() == 1);
		// Held, it gathers speed.
		for (int i = 0; i < 40; i++) {
			wheel_turn(true);
			run_for(80);
		}
		assert(chosen_row() > 60);
	}

	// Opened from Now Playing it begins on the song that is on.
	snprintf(playing_file, sizeof(playing_file), "/music/artist/album_120/01.flac");
	medialist_open_at_playing("all", LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE, NULL);
	wheel_page_shown(lv_screen_active(), true);
	run_for(300);
	assert(chosen_row() == 120);
	turn(true);
	assert(chosen_row() == 121);

	wheel_exempt(lv_screen_active());
	assert(!wheel_turn(true) && !wheel_select() && !wheel_chosen());
	puts("PASS wheel: every row of the library lists, both ways");
	return 0;
}
