// The library's lists on the real medialist.c, in the iPod nano's format: songs
// in rows of 30 with nothing but their names, records in rows of 50 under each
// other with the cover at the left, an artist's under "All Songs", and the two
// rows at the foot of On-The-Go. Nothing is a grid any more.

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lvgl/lvgl.h"
#include "src/gui/board_profile.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/library/medialist.h"
#include "src/gui/library/playlistpage.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/nowplaying/trackmenu.h"
#include "src/gui/settings/musicsettings.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/ipodbar.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/gui/shell/wheel.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"
#include "src/system/library/library.h"
#include "src/system/library/playlists.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playlist.h"

#define W 240
#define H 320

static uint32_t framebuffer[W * H];

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
	(void)area;
	(void)px_map;
	lv_display_flush_ready(disp);
}

lv_font_t font_ui_14, font_ui_16, font_ui_18, font_ui_20, font_ui_20_bold;
lv_font_t font_ui_22, font_ui_22_bold, font_ui_24, font_ui_24_bold;
lv_font_t font_ui_26, font_ui_28, font_ui_32, font_ui_64_bold;

static void init_fonts(void) {
	lv_font_t *all[] = {&font_ui_14, &font_ui_16, &font_ui_18, &font_ui_20, &font_ui_20_bold,
						&font_ui_22, &font_ui_22_bold, &font_ui_24, &font_ui_24_bold, &font_ui_26,
						&font_ui_28, &font_ui_32, &font_ui_64_bold};
	for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
		*all[i] = lv_font_montserrat_14;
	}
	font_ui_18 = lv_font_montserrat_16;
	font_ui_20 = font_ui_22 = font_ui_24 = lv_font_montserrat_16;
}

// ---- Stubs ----------------------------------------------------------------

const char *tr(const char *key) { return strcmp(key, "songs_count") == 0 ? "%d Songs" : key; }
void bootlogo_set(int choice, bool dark) { (void)choice; (void)dark; }
bool bootpic_present(void) { return false; }

void fonts_register_change(void (*cb)(void)) { (void)cb; }
int fonts_text_size(void) { return FONTS_TEXT_NORMAL; }
bool player_sheet_drag_active(void) { return false; }
bool player_sheet_is_open(void) { return false; }
void player_sheet_attach_drag(lv_obj_t *obj, bool opening) { (void)obj; (void)opening; }
bool switcher_back_drag_active(void) { return false; }
void switcher_attach_back_gesture(lv_obj_t *screen) { (void)screen; }
void switcher_mark_fresh_start(lv_obj_t *screen) { (void)screen; }
static int press_claims;
void switcher_claim_press(void) { press_claims++; }
static int went_back;
void switcher_navigate_back(void) { went_back++; }
void switch_screen(lv_obj_t *target) {
	if (target) {
		lv_screen_load(target);
	}
}

lv_obj_t *player_screen = NULL;
void player_play_file(const char *filepath) { (void)filepath; }
void player_refresh_now_playing(void) {}
void trackmenu_details_open(const char *path) { (void)path; }
void playlistpage_add_track(const char *track_path) { (void)track_path; }
void playlistpage_add_tracks(const char *const *paths, int count) { (void)paths; (void)count; }
void playlistpage_add_favourites(const char *const *paths, int count) { (void)paths; (void)count; }
static popover_item_t popover_items[12];
static int popover_count;
void popover_show(lv_obj_t *anchor, const popover_item_t *items, int count) {
	(void)anchor;
	assert(count <= 12);
	memcpy(popover_items, items, (size_t)count * sizeof(*items));
	popover_count = count;
}
void confirm_show(const char *title, const char *message, const char *ok_label, void (*on_ok)(void *user), void *user) {
	(void)title; (void)message; (void)ok_label;
	on_ok(user);
}
void gui_notify_no_card(void) {}
void gui_notify_popup(const char *text) { (void)text; }
void toast_success(const char *text) { (void)text; }
void toast_error(const char *text) { (void)text; }
// The real scrolltext.c is linked (medialist's rows ask it to scroll), so
// scrolltext_apply() is not stubbed here: it is the real binding.
void power_pause_in_standby(lv_timer_t *timer) { (void)timer; }
bool musicsettings_allow_delete(void) { return false; }
bool musicsettings_endless_shuffle(void) { return false; }

void coverloader_start(void) {}
void coverloader_request(int slot, const char *path, int size) { (void)slot; (void)path; (void)size; }
bool coverloader_take(int slot, cover_image_t *out, bool *finished) {
	(void)slot;
	(void)out;
	if (finished) {
		*finished = false;
	}
	return false;
}
void coverloader_release(int slot) { (void)slot; }
void cover_free(cover_image_t *img) { (void)img; }

static char playing_file[128], playing_album[64];
void device_state_get(device_state_t *out) {
	memset(out, 0, sizeof(*out));
	snprintf(out->current_file, sizeof(out->current_file), "%s", playing_file);
}
void device_state_queue_changed(void) {}
static int played = -1;
bool device_state_play_index(library_index_t *ix, int start_index) {
	free(ix);
	played = start_index;
	return true;
}
void device_state_play_list(const char *const *list, int count, int start_index) {
	(void)list; (void)count; (void)start_index;
}
bool device_state_album_chaining(void) { return false; }
void device_state_set_album_chaining_random(bool on) { (void)on; }
void device_state_refresh_normalization(void) {}
bool playlist_insert_next(const char *path) { (void)path; return false; }
const char *playlist_card_root(void) { return ""; }
void playlist_set_album(const char *album) { (void)album; }
void playlist_set_mode(playback_mode_t mode) { (void)mode; }
bool playlists_remove_track(const char *name, const char *track_path) { (void)name; (void)track_path; return false; }
static char renamed_to[64];
static int deleted;
bool playlists_exists(const char *name) { return strcmp(name, "On-The-Go 1") == 0 || strcmp(name, "On-The-Go 2") == 0; }
bool playlists_rename(const char *old_name, const char *new_name) {
	assert(strcmp(old_name, PLAYLISTS_ON_THE_GO) == 0);
	snprintf(renamed_to, sizeof(renamed_to), "%s", new_name);
	return true;
}
bool playlists_delete(const char *name) {
	assert(strcmp(name, PLAYLISTS_ON_THE_GO) == 0);
	deleted++;
	return true;
}
int playlists_remove_positions(const char *name, const int *positions, int count) {
	(void)name; (void)positions; (void)count; return 0;
}

static const uint8_t GLYPH_BYTES[4] = {0xff, 0xff, 0xff, 0xff};
#define DUMMY_ICON(name) \
	lv_image_dsc_t name = {.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = 2, .h = 2, .stride = 2}, \
								 .data = GLYPH_BYTES, .data_size = sizeof(GLYPH_BYTES)}

DUMMY_ICON(icon_check);
DUMMY_ICON(icon_chevron_right);
DUMMY_ICON(icon_close);
DUMMY_ICON(icon_grip);
DUMMY_ICON(icon_heart_filled);
DUMMY_ICON(icon_heart_outline);
DUMMY_ICON(icon_list_plus);
DUMMY_ICON(icon_list_queue);
DUMMY_ICON(icon_list_x);
DUMMY_ICON(icon_music2);
DUMMY_ICON(icon_trash);

// ---- Fake library index (4 albums) ----------------------------------------

struct library_index {
	library_list_t kind;
	int count;
};

static int fake_album_count = 4;
// The list asked for last.
static library_list_t opened_kind;
static library_filter_t opened_filter;
static char opened_value[64];

static const struct {
	const char *name;
	const char *path;
	const char *artist;
} ALBUMS[4] = {
	{"In Rainbows", "/music/radiohead/in_rainbows/01.flac", "Radiohead"},
	{"Orbital", "/music/orbital/brown/01.flac", "Orbital"},
	{"Mezzanine", "/music/massive/mezzanine/01.flac", "Massive Attack"},
	{"1999", "/music/prince/1999/01.flac", "Prince"},
};

bool library_is_open(void) { return true; }
uint32_t library_play_counts_revision(void) { return 1; }
library_index_t *library_index_open(library_list_t kind, library_filter_t filter, const char *value,
									 library_order_t order, bool desc) {
	(void)order; (void)desc;
	opened_kind = kind;
	opened_filter = filter;
	snprintf(opened_value, sizeof(opened_value), "%s", value ? value : "");
	library_index_t *ix = calloc(1, sizeof(*ix));
	ix->kind = kind;
	ix->count = fake_album_count;
	return ix;
}
void library_index_close(library_index_t *ix) { free(ix); }
int library_index_count(const library_index_t *ix) { return ix ? ix->count : 0; }
bool library_index_stale(const library_index_t *ix) { (void)ix; return false; }
library_index_t *library_index_clone(const library_index_t *ix) {
	library_index_t *c = calloc(1, sizeof(*c));
	c->kind = ix->kind;
	c->count = ix->count;
	return c;
}
int library_index_window(const library_index_t *ix, int offset, int count, library_row_cb cb, void *user) {
	int total = ix ? ix->count : 0;
	int n = 0;
	for (int i = offset; i < total && n < count; i++, n++) {
		if (total == 4) {
			if (!cb(ALBUMS[i].name, ALBUMS[i].path, ALBUMS[i].artist, user)) {
				break;
			}
		} else {
			char name[64], path[128];
			snprintf(name, sizeof(name), "Album %02d", i + 1);
			snprintf(path, sizeof(path), "/music/artist/album_%02d/01.flac", i + 1);
			if (!cb(name, path, "Prolific Artist", user)) {
				break;
			}
		}
	}
	return n;
}
static int ptr_x, ptr_y;
static lv_indev_state_t ptr_state = LV_INDEV_STATE_RELEASED;
static void read_pointer_cb(lv_indev_t *indev, lv_indev_data_t *data) {
	(void)indev;
	data->point.x = ptr_x;
	data->point.y = ptr_y;
	data->state = ptr_state;
}

bool library_index_buckets(const library_index_t *ix, int counts[LIBRARY_INDEX_BUCKETS]) {
	memset(counts, 0, sizeof(int) * LIBRARY_INDEX_BUCKETS);
	if (ix && ix->count >= 30) {
		int half = ix->count / 2;
		counts[1] = half;              // 'A'
		counts[15] = ix->count - half; // 'O' starts at `half`
	}
	return true;
}
// Two albums a year from 1990 on.
int library_index_year_starts(const library_index_t *ix, int *years, int *rows, int max) {
	int n = 0;
	for (int row = 0; ix && row < ix->count && n < max; row += 2, n++) {
		years[n] = 1990 + row / 2;
		rows[n] = row;
	}
	return n;
}
char library_index_letter(const char *name) { return name && name[0] ? name[0] : '#'; }
int library_index_slot(char letter) {
	if (letter >= 'A' && letter <= 'Z') {
		return 1 + (letter - 'A');
	}
	return 0;
}
static int number_in(const library_index_t *ix, const char *text, const char *format) {
	int number = 0;
	return ix && sscanf(text, format, &number) == 1 && number <= ix->count ? number - 1 : -1;
}
int library_index_find_name(const library_index_t *ix, const char *name) { return number_in(ix, name, "Album %d"); }
int library_index_find_path(const library_index_t *ix, const char *path) {
	return number_in(ix, path, "/music/artist/album_%d");
}
// "Mezzanine" has one song, every other record thirteen.
int library_album_track_count(const char *value) { return strcmp(value, "Mezzanine") == 0 ? 1 : 13; }
void library_album_title(const char *value, char *out, size_t size) {
	snprintf(out, size, "%s", value ? value : "");
}
bool library_album_same(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }
// The advisory flag comes from the database in the player; these rows are
// synthetic, so none of them is explicit.
bool library_track_explicit(const char *path) { (void)path; return false; }
bool library_album_explicit(const char *value) { (void)value; return false; }
bool library_track_album_value(const char *path, char *out, size_t out_size) {
	(void)path;
	snprintf(out, out_size, "%s", playing_album);
	return playing_album[0] != '\0';
}
bool library_fav_contains(const char *path) { (void)path; return false; }
bool library_fav_toggle(const char *path, const char *name, const char *artist) {
	(void)path; (void)name; (void)artist; return false;
}
int library_fav_remove_many(const char *const *paths, int count) { (void)paths; (void)count; return 0; }
int library_remove_tracks(const char *const *paths, int count) { (void)paths; (void)count; return 0; }
bool library_playlist_move(const char *name, int from, int to) { (void)name; (void)from; (void)to; return false; }

// ---- Helpers --------------------------------------------------------------

static lv_obj_t *find_label(lv_obj_t *obj, const char *text) {
	uint32_t count = lv_obj_get_child_count(obj);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *child = lv_obj_get_child(obj, (int32_t)i);
		if (lv_obj_check_type(child, &lv_label_class) && strcmp(lv_label_get_text(child), text) == 0) {
			return child;
		}
		lv_obj_t *found = find_label(child, text);
		if (found) {
			return found;
		}
	}
	return NULL;
}

// A row hangs off the canvas, the canvas off the list.
static lv_obj_t *row_named(lv_obj_t *screen, const char *text) {
	lv_obj_t *label = find_label(screen, text);
	return label ? lv_obj_get_parent(label) : NULL;
}

static lv_obj_t *list_of(lv_obj_t *row) { return lv_obj_get_parent(lv_obj_get_parent(row)); }

// Where a text's baseline is in its row.
static int base_of(lv_obj_t *label) {
	const lv_font_t *font = lv_obj_get_style_text_font(label, 0);
	return lv_obj_get_y(label) + lv_font_get_line_height(font) - font->base_line;
}

// A record: its cover square at the left edge, the name over the second line.
static void check_record(lv_obj_t *screen, const char *name, const char *second, int y) {
	lv_obj_t *row = row_named(screen, name);
	assert(row && !lv_obj_is_hidden(row));
	assert(lv_obj_get_x(row) == 0 && lv_obj_get_y(row) == y && lv_obj_get_height(row) == 50);
	lv_obj_t *icon = lv_obj_get_child(row, 0);
	assert(!lv_obj_is_hidden(icon) && lv_obj_get_x(icon) == 0 && lv_obj_get_y(icon) == 0);
	assert(lv_obj_get_width(icon) == 50 && lv_obj_get_height(icon) == 50);
	lv_obj_t *label = lv_obj_get_child(row, 1), *detail = lv_obj_get_child(row, 2);
	assert(lv_obj_get_x(label) == 60 && base_of(label) == 21);
	assert(!lv_obj_is_hidden(detail) && lv_obj_get_x(detail) == 60 && base_of(detail) == 39);
	assert(strcmp(lv_label_get_text(detail), second) == 0);
}

static void menu_pick(const char *tag) {
	for (int i = 0; i < popover_count; i++) {
		if (strcmp(popover_items[i].label, tag) == 0) {
			popover_items[i].action(popover_items[i].user);
			return;
		}
	}
	fprintf(stderr, "no '%s' in the menu\n", tag);
	assert(!"menu item");
}

static bool menu_has(const char *tag) {
	for (int i = 0; i < popover_count; i++) {
		if (strcmp(popover_items[i].label, tag) == 0) {
			return true;
		}
	}
	return false;
}

static void dump_snapshot(lv_obj_t *screen, const char *tag) {
	const char *prefix = getenv("SONIX_LISTS_SNAPSHOTS");
	if (!prefix || !prefix[0]) {
		return;
	}
	lv_obj_update_layout(screen);
	lv_draw_buf_t *shot = lv_snapshot_take(screen, LV_COLOR_FORMAT_RGB888);
	assert(shot);
	char path[512];
	snprintf(path, sizeof(path), "%s-%s.ppm", prefix, tag);
	FILE *file = fopen(path, "wb");
	assert(file);
	fprintf(file, "P6\n%u %u\n255\n", shot->header.w, shot->header.h);
	for (uint32_t y = 0; y < shot->header.h; y++) {
		const uint8_t *row = shot->data + y * shot->header.stride;
		for (uint32_t x = 0; x < shot->header.w; x++) {
			uint8_t rgb[] = {row[x * 3 + 2], row[x * 3 + 1], row[x * 3]};
			assert(fwrite(rgb, sizeof(rgb), 1, file) == 1);
		}
	}
	assert(fclose(file) == 0);
	lv_draw_buf_destroy(shot);
}

int main(void) {
	char dir[] = "/tmp/sonix-albumgrid-ui-XXXXXX";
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
	lv_tick_inc(10);

	gui_config_t cfg = {
		.screen_width = W,
		.screen_height = H,
		.padding = 6,
		.top_bar_height = 24,
		.sd_root_path = dir,
	};

	medialist_screen = lv_obj_create(NULL);
	medialist_tracks_screen = lv_obj_create(NULL);
	medialist_albums_screen = lv_obj_create(NULL);
	medialist_init(&cfg);

	// Every record: one under the other, whose it is on the second line.
	medialist_open("albums", LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_NONE, NULL);
	lv_obj_update_layout(medialist_screen);
	dump_snapshot(medialist_screen, "records");
	for (int i = 0; i < 4; i++) {
		check_record(medialist_screen, ALBUMS[i].name, ALBUMS[i].artist, i * 50);
		assert(lv_obj_get_width(row_named(medialist_screen, ALBUMS[i].name)) == W);
	}

	// An artist opens on the records, "All Songs" over them, and there the second
	// line is how many songs a record has.
	medialist_open("artists", LIBRARY_LIST_ARTISTS, LIBRARY_FILTER_NONE, NULL);
	lv_obj_update_layout(medialist_screen);
	lv_obj_t *artist = row_named(medialist_screen, ALBUMS[1].name);
	assert(lv_obj_get_height(artist) == 30 && lv_obj_is_hidden(lv_obj_get_child(artist, 0)));
	lv_obj_send_event(artist, LV_EVENT_CLICKED, NULL);
	assert(lv_screen_active() == medialist_albums_screen);
	assert(opened_kind == LIBRARY_LIST_ALBUMS && opened_filter == LIBRARY_FILTER_ARTIST);
	assert(strcmp(opened_value, ALBUMS[1].name) == 0);
	lv_obj_update_layout(medialist_albums_screen);
	dump_snapshot(medialist_albums_screen, "artist");
	lv_obj_t *all = row_named(medialist_albums_screen, "all_songs");
	assert(all && !lv_obj_is_hidden(all) && lv_obj_get_y(all) == 0 && lv_obj_get_height(all) == 50);
	for (int i = 0; i < 4; i++) {
		check_record(medialist_albums_screen, ALBUMS[i].name, i == 2 ? "one_song" : "13 Songs", 50 + i * 50);
	}
	lv_obj_send_event(all, LV_EVENT_CLICKED, NULL);
	assert(lv_screen_active() == medialist_tracks_screen);
	assert(opened_kind == LIBRARY_LIST_TRACKS && opened_filter == LIBRARY_FILTER_ARTIST);
	assert(strcmp(opened_value, ALBUMS[1].name) == 0);

	// A record opens on its songs: names and nothing else. The one that is on
	// gives way to the speaker.
	snprintf(playing_file, sizeof(playing_file), "%s", ALBUMS[2].path);
	medialist_notify_now_playing();
	lv_screen_load(medialist_albums_screen);
	lv_obj_send_event(row_named(medialist_albums_screen, ALBUMS[0].name), LV_EVENT_CLICKED, NULL);
	assert(opened_kind == LIBRARY_LIST_TRACKS && opened_filter == LIBRARY_FILTER_ALBUM);
	lv_obj_update_layout(medialist_tracks_screen);
	dump_snapshot(medialist_tracks_screen, "songs");
	for (int i = 0; i < 4; i++) {
		lv_obj_t *row = row_named(medialist_tracks_screen, ALBUMS[i].name);
		lv_obj_t *label = lv_obj_get_child(row, 1);
		assert(lv_obj_get_y(row) == i * 30 && lv_obj_get_height(row) == 30);
		assert(lv_obj_get_x(label) == 5 && base_of(label) == 21);
		assert(lv_obj_is_hidden(lv_obj_get_child(row, 0)) && lv_obj_is_hidden(lv_obj_get_child(row, 2)));
		assert(lv_obj_get_width(label) == (i == 2 ? 209 : 230));
	}
	lv_obj_send_event(row_named(medialist_tracks_screen, ALBUMS[3].name), LV_EVENT_CLICKED, NULL);
	assert(played == 3);
	playing_file[0] = '\0';

	// Held, a song is asked what to do with it; "Select" brings the strip in
	// between the title and the list, and letting go of the last one takes it away.
	lv_obj_t *song0 = row_named(medialist_tracks_screen, ALBUMS[0].name);
	lv_obj_t *song1 = row_named(medialist_tracks_screen, ALBUMS[1].name);
	lv_obj_t *songs = list_of(song0);
	lv_obj_send_event(song0, LV_EVENT_LONG_PRESSED, NULL);
	assert(menu_has("add_to_queue") && menu_has("add_to_playlist") && menu_has("details"));
	menu_pick("medialist_select");
	lv_obj_send_event(song1, LV_EVENT_CLICKED, NULL);
	lv_obj_update_layout(medialist_tracks_screen);
	dump_snapshot(medialist_tracks_screen, "selected");
	assert(lv_obj_get_y(songs) == IPODBAR_H + 36 && lv_obj_get_height(songs) == H - IPODBAR_H - 36);
	played = -1;
	lv_obj_send_event(song0, LV_EVENT_CLICKED, NULL);
	lv_obj_send_event(song1, LV_EVENT_CLICKED, NULL);
	assert(played == -1);
	lv_obj_update_layout(medialist_tracks_screen);
	assert(lv_obj_get_y(songs) == IPODBAR_H && lv_obj_get_height(songs) == H - IPODBAR_H);

	// On-The-Go ends in two rows no other playlist has. Saved, it takes the next
	// number that is free; cleared, it goes. Both leave the page.
	medialist_open("Road", LIBRARY_LIST_PLAYLIST, LIBRARY_FILTER_NONE, "Road");
	lv_obj_t *save = row_named(medialist_tracks_screen, "on_the_go_save");
	lv_obj_t *clear = row_named(medialist_tracks_screen, "on_the_go_clear");
	assert(save && clear && lv_obj_is_hidden(save) && lv_obj_is_hidden(clear));
	medialist_open(PLAYLISTS_ON_THE_GO, LIBRARY_LIST_PLAYLIST, LIBRARY_FILTER_NONE, PLAYLISTS_ON_THE_GO);
	lv_obj_update_layout(medialist_tracks_screen);
	dump_snapshot(medialist_tracks_screen, "on-the-go");
	assert(!lv_obj_is_hidden(save) && lv_obj_get_y(save) == 4 * 30);
	assert(!lv_obj_is_hidden(clear) && lv_obj_get_y(clear) == 5 * 30);
	lv_obj_send_event(save, LV_EVENT_CLICKED, NULL);
	assert(strcmp(renamed_to, "On-The-Go 3") == 0 && went_back == 1 && deleted == 0);
	lv_obj_send_event(clear, LV_EVENT_CLICKED, NULL);
	assert(deleted == 1 && went_back == 2);

	// More records than there are row objects: each where it belongs on the way
	// down and bound again on the way up.
	const int counts_to_check[] = {13, 16, 17, 19, 35};
	for (size_t ci = 0; ci < sizeof(counts_to_check) / sizeof(counts_to_check[0]); ci++) {
		int total = counts_to_check[ci];
		fake_album_count = total;
		char name[64];
		snprintf(name, sizeof(name), "Prolific Artist %d", total);
		medialist_open(name, LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_ARTIST, name);
		lv_obj_update_layout(medialist_albums_screen);
		lv_obj_t *list = list_of(row_named(medialist_albums_screen, "Album 01"));
		assert(lv_obj_get_height(lv_obj_get_child(list, 0)) == 50 + total * 50);
		for (int step = 0; step < 2 * total; step++) {
			int i = step < total ? step : 2 * total - 1 - step;
			lv_obj_scroll_to_y(list, 50 + i * 50, LV_ANIM_OFF);
			lv_obj_update_layout(medialist_albums_screen);
			snprintf(name, sizeof(name), "Album %02d", i + 1);
			lv_obj_t *row = row_named(medialist_albums_screen, name);
			assert(row && !lv_obj_is_hidden(row) && lv_obj_get_y(row) == 50 + i * 50);
			assert(lv_obj_get_width(row) == W - THEME_IPOD_SCROLLBAR_W);
			lv_area_t a;
			lv_obj_get_coords(row, &a);
			assert(a.y1 >= IPODBAR_H && a.y2 < H);
		}
	}

	// The A-Z strip over 60 records: a letter lands on its first row.
	medialist_open("artists", LIBRARY_LIST_ARTISTS, LIBRARY_FILTER_NONE, NULL);
	fake_album_count = 60;
	medialist_open("albums_60", LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_NONE, NULL);
	lv_obj_update_layout(medialist_screen);
	lv_obj_t *top_lbl1 = find_label(medialist_screen, "Album 01");
	assert(top_lbl1);
	lv_obj_t *top_list = list_of(lv_obj_get_parent(top_lbl1));
	// Scrolling alone does not bring the A-Z strip up.
	lv_obj_scroll_to_y(top_list, 50, LV_ANIM_OFF);
	lv_obj_send_event(top_list, LV_EVENT_SCROLL, NULL);
	lv_obj_update_layout(medialist_screen);
	lv_obj_t *letter_o = find_label(medialist_screen, "O");
	assert(letter_o && lv_obj_is_hidden(lv_obj_get_parent(letter_o)));
	dump_snapshot(medialist_screen, "scrolled");

	lv_indev_t *indev = lv_indev_create();
	lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(indev, read_pointer_cb);
	ptr_x = 0; ptr_y = 0; ptr_state = LV_INDEV_STATE_RELEASED;
	lv_indev_read(indev);

	// A tap on the scrollbar does, and moves nothing.
	int before = lv_obj_get_scroll_y(top_list);
	ptr_x = 236;
	ptr_y = 250;
	ptr_state = LV_INDEV_STATE_PRESSED;
	lv_indev_read(indev);
	assert(!lv_obj_is_hidden(lv_obj_get_parent(letter_o)));
	lv_tick_inc(30);
	ptr_state = LV_INDEV_STATE_RELEASED;
	lv_indev_read(indev);
	lv_obj_update_layout(medialist_screen);
	assert(lv_obj_get_scroll_y(top_list) == before);
	lv_area_t oa;
	lv_obj_get_coords(letter_o, &oa);

	ptr_x = (oa.x1 + oa.x2) / 2;
	ptr_y = (oa.y1 + oa.y2) / 2;
	ptr_state = LV_INDEV_STATE_PRESSED;
	lv_indev_read(indev);
	lv_tick_inc(30);
	ptr_state = LV_INDEV_STATE_RELEASED;
	lv_indev_read(indev);
	lv_obj_update_layout(medialist_screen);

	assert(lv_obj_get_scroll_y(top_list) == 30 * 50);
	lv_obj_t *lbl31 = find_label(medialist_screen, "Album 31");
	assert(lbl31 && !lv_obj_is_hidden(lv_obj_get_parent(lbl31)));

	// By year the strip jumps to years the way it jumps to letters: 60 albums,
	// 30 years, and a tap on '99 lands on the first album of 1999.
	lv_obj_send_event(row_named(medialist_screen, "Album 31"), LV_EVENT_LONG_PRESSED, NULL);
	menu_pick("medialist_sort");
	assert(popover_count == 6);
	popover_items[4].action(popover_items[4].user); // year, ascending
	lv_obj_scroll_to_y(top_list, 50, LV_ANIM_OFF);
	lv_obj_send_event(top_list, LV_EVENT_SCROLL, NULL);
	lv_obj_update_layout(medialist_screen);
	lv_obj_t *year_label = find_label(medialist_screen, "90");
	assert(year_label && lv_obj_is_hidden(lv_obj_get_parent(year_label)));
	// Pressed on the scrollbar and slid in one go: the strip comes up under the
	// finger and the list follows it.
	lv_tick_inc(1000);
	ptr_x = 236;
	ptr_y = 200;
	ptr_state = LV_INDEV_STATE_PRESSED;
	lv_indev_read(indev);
	lv_obj_update_layout(medialist_screen);
	assert(!lv_obj_is_hidden(lv_obj_get_parent(year_label)));
	dump_snapshot(medialist_screen, "years");
	lv_obj_get_coords(year_label, &oa);
	lv_obj_t *last_label = find_label(medialist_screen, "19");
	assert(last_label);
	lv_area_t la;
	lv_obj_get_coords(last_label, &la);
	lv_tick_inc(30);
	ptr_y = oa.y1 + ((la.y2 - oa.y1) * 19 + 29) / 60; // the middle of the 10th of 30
	ptr_state = LV_INDEV_STATE_PRESSED;
	press_claims = 0;
	lv_indev_read(indev);
	assert(press_claims == 1); // the slide is the strip's, not the page's swipe home
	lv_tick_inc(30);
	ptr_state = LV_INDEV_STATE_RELEASED;
	lv_indev_read(indev);
	lv_obj_update_layout(medialist_screen);
	assert(find_label(medialist_screen, "1999"));
	assert(lv_obj_get_scroll_y(top_list) == 18 * 50);
	dump_snapshot(medialist_screen, "year-jump");
	// Left alone, it goes.
	for (int i = 0; i < 20; i++) {
		lv_tick_inc(100);
		lv_timer_handler();
	}
	assert(lv_obj_is_hidden(lv_obj_get_parent(year_label)));

	// From Now Playing a list begins on the song that is on, and on its record.
	fake_album_count = 200;
	snprintf(playing_file, sizeof(playing_file), "/music/artist/album_120/01.flac");
	snprintf(playing_album, sizeof(playing_album), "Album 150");
	medialist_open_at_playing("All", LIBRARY_LIST_TRACKS, LIBRARY_FILTER_ALBUM, "All");
	lv_obj_update_layout(medialist_tracks_screen);
	lv_obj_t *row = row_named(medialist_tracks_screen, "Album 120");
	assert(row && !lv_obj_is_hidden(row));
	assert(lv_obj_get_scroll_y(list_of(row)) == 119 * 30 - (300 - 30) / 2);
	medialist_open_at_playing("Artist", LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_ARTIST, "Artist");
	lv_obj_update_layout(medialist_albums_screen);
	row = row_named(medialist_albums_screen, "Album 150");
	assert(row && !lv_obj_is_hidden(row));
	assert(lv_obj_get_scroll_y(list_of(row)) == 150 * 50 - (300 - 50) / 2);

	printf("lists-ui: songs, records, All Songs, On-The-Go, selection and the jump strips\n");
	return 0;
}
