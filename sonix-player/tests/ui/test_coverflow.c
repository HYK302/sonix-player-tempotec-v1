// Cover Flow: where everything stands, measured on the frame itself, both ways
// round; what the keys, a finger and two presses of the power button do; the
// way in and out; and that nothing of it is left behind once it is closed.
//
//     test_coverflow <language dir>
//
// Real: coverflow.c, ipodmarks.c, config and translations. The library, the
// covers and the player are made up here.
#include "src/gui/nowplaying/coverflow.c"

#include <assert.h>
#include <unistd.h>

#include "lvgl/src/misc/lv_timer_private.h"
#include "src/system/bluetooth/bluetooth.h"
#include "src/system/net/wifi.h"

#define W 240
#define H 320
#define ALBUMS_MAX 1000
#define SONGS 12

lv_font_t font_ui_14; // LVGL's own default here
void theme_icon_fit_scale(lv_obj_t *icon, const lv_image_dsc_t *source, int drawn_px) {
	(void)icon;
	(void)source;
	(void)drawn_px;
}

#ifndef OWN_FACES
lv_font_t font_ipod_title, font_ipod_name, font_ipod_sub, font_ipod_ask, font_ipod_by, font_ipod_letter;
static void faces_make(void) {
	lv_font_t *all[] = {&font_ipod_title, &font_ipod_name, &font_ipod_sub, &font_ipod_ask, &font_ipod_by, &font_ipod_letter};
	for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
		*all[i] = lv_font_montserrat_14;
	}
}
#endif

// ---------------------------------------------------------------------------
// The library
// ---------------------------------------------------------------------------

struct library_index {
	bool songs;
	int album;
};
static int albums_there = 40, indexes_open, reading_ms;
static bool card = true, stale;
static char long_name[300];

static int album_number(const char *value) {
	int n = -1;
	(void)sscanf(value, "Album %d", &n);
	return n;
}

bool library_is_open(void) { return card; }
library_index_t *library_index_open(library_list_t kind, library_filter_t filter, const char *value, library_order_t order,
									bool desc) {
	assert(!desc);
	library_index_t *ix = calloc(1, sizeof(*ix));
	ix->songs = kind == LIBRARY_LIST_TRACKS;
	if (ix->songs) {
		assert(filter == LIBRARY_FILTER_ALBUM && strchr(value, LIBRARY_ALBUM_KEY_SEP));
		ix->album = album_number(value);
		lv_tick_inc((uint32_t)reading_ms); // as long as a card takes
	} else {
		assert(kind == LIBRARY_LIST_ALBUMS && order == LIBRARY_ORDER_ARTIST);
	}
	indexes_open++;
	return ix;
}
void library_index_close(library_index_t *ix) {
	indexes_open -= ix != NULL;
	free(ix);
}
library_index_t *library_index_clone(const library_index_t *ix) {
	library_index_t *copy = malloc(sizeof(*copy));
	*copy = *ix;
	indexes_open++;
	return copy;
}
int library_index_count(const library_index_t *ix) { return !ix ? 0 : ix->songs ? SONGS : albums_there; }
bool library_index_stale(const library_index_t *ix) { return !ix || stale; }
#ifndef OWN_NAMES
static const char *album_name(int i) { return i == 7 ? long_name : "Name"; }
static const char *album_artist(int i) {
	static char text[32];
	snprintf(text, sizeof(text), "%c Artist", i == albums_there - 1 ? '5' : 'A' + i * 26 / albums_there);
	return text;
}
static const char *song_name(int album, int i) {
	static char text[300];
	snprintf(text, sizeof(text), "Song %d of %d%s", i, album, i == 3 ? " and so on, for much longer than there is room" : "");
	return text;
}
#endif
int library_index_window(const library_index_t *ix, int offset, int count, library_row_cb cb, void *user) {
	int given = 0;
	for (int i = offset; i < offset + count && i < library_index_count(ix); i++, given++) {
		char path[64], name[400];
		if (ix->songs) {
			snprintf(path, sizeof(path), "/m/%d/%d.flac", ix->album, i);
			snprintf(name, sizeof(name), "%s", song_name(ix->album, i));
		} else {
			snprintf(path, sizeof(path), "/m/%d/0.flac", i);
			snprintf(name, sizeof(name), "Album %d%c%d", i, LIBRARY_ALBUM_KEY_SEP, i);
		}
		if (!cb(name, path, ix->songs ? "" : album_artist(i), user)) {
			break;
		}
	}
	return given;
}
int library_index_find_name(const library_index_t *ix, const char *name) {
	int n = album_number(name);
	return n < library_index_count(ix) ? n : -1;
}
void library_album_title(const char *value, char *out, size_t size) { snprintf(out, size, "%s", album_name(album_number(value))); }
bool library_track_album_value(const char *path, char *out, size_t size) {
	int album;
	if (sscanf(path, "/m/%d/", &album) != 1) {
		return false;
	}
	snprintf(out, size, "Album %d%c%d", album, LIBRARY_ALBUM_KEY_SEP, album);
	return true;
}
char library_index_letter(const char *name) { return name[0]; }

// ---------------------------------------------------------------------------
// Covers: one colour each, and none at all on every album whose number ends in 9
// ---------------------------------------------------------------------------

static int asked_for[COVERLOADER_SLOTS];
static bool in_cache = true;
static long big_bytes;

void *big_alloc(size_t size) {
	big_bytes += (long)size;
	return calloc(1, size);
}
void big_free(void *ptr, size_t size) {
	big_bytes -= ptr ? (long)size : 0;
	free(ptr);
}
#ifndef OWN_COVERS
static uint32_t cover_rgb(int album) { return 0x400000u + (uint32_t)(album * 37 % 200) * 0x100u + (uint32_t)(album * 91 % 250); }
static bool cover_make(int album, int size, cover_image_t *out) {
	memset(out, 0, sizeof(*out));
	if (album % 10 == 9) {
		return false;
	}
	int w = album % 10 == 8 ? size * 2 / 3 : size; // one that is not square
	uint16_t *px = malloc((size_t)w * (size_t)size * 2);
	for (int i = 0; i < w * size; i++) {
		px[i] = rgb(cover_rgb(album));
	}
	out->pixels = (uint8_t *)px;
	out->dsc.header.w = (uint32_t)w;
	out->dsc.header.h = (uint32_t)size;
	out->dsc.header.stride = (uint32_t)w * 2;
	return true;
}
#endif
void cover_free(cover_image_t *img) {
	free(img->pixels);
	memset(img, 0, sizeof(*img));
}
bool cover_thumb_cached(const char *path, int size, cover_image_t *out) {
	return in_cache && cover_make(atoi(path + 3), size, out);
}
void coverloader_start(void) {}
void coverloader_request(int slot, const char *path, int size) {
	assert(slot >= COVERLOADER_COVERFLOW_BASE && slot < COVERLOADER_SLOTS && size == COVER);
	asked_for[slot] = atoi(path + 3) + 1;
}
void coverloader_release(int slot) { asked_for[slot] = 0; }
bool coverloader_take(int slot, cover_image_t *out, bool *finished) {
	int album = asked_for[slot] - 1;
	*finished = album >= 0;
	asked_for[slot] = 0;
	return *finished && cover_make(album, COVER, out);
}

// ---------------------------------------------------------------------------
// The player and the rest
// ---------------------------------------------------------------------------

static device_state_t state_now;
static int played = -1, toggles, popups, suspends, resumes;
static char queue_album[300];
static bool sheet_up, saver_up, panel_open, ringing, upside_down;

void device_state_get(device_state_t *out) { *out = state_now; }
bool device_state_play_index(library_index_t *ix, int index) {
	library_index_close(ix);
	played = index;
	snprintf(state_now.current_file, sizeof(state_now.current_file), "/m/%d/%d.flac", ix ? album_number(back_album) : 0, index);
	state_now.status = AUDIO_STATUS_PLAYING;
	return true;
}
void device_state_refresh_normalization(void) {}
void playlist_set_album(const char *album) { snprintf(queue_album, sizeof(queue_album), "%s", album); }
void player_refresh_now_playing(void) {}
void player_key_play_pause(void) { toggles++; }
bool player_sheet_is_open(void) { return sheet_up; }
bool screensaver_is_visible(void) { return saver_up; }
void screensaver_hide(void) { saver_up = false; }
bool playermenu_is_open(void) { return panel_open; }
void playermenu_close(bool animate) {
	(void)animate;
	panel_open = false;
}
bool wifitransfer_get_enabled(void) { return false; }
bool timepage_ring_showing(void) { return ringing; }
bool screenlock_is_up(void) { return false; }
bool usbdac_is_active(void) { return false; }
bool btreceiver_is_active(void) { return false; }
void videoplayer_ui_suspend(void) { suspends++; }
void videoplayer_ui_resume(void) { resumes++; }
void gui_notify_no_card(void) { popups++; }
void gui_notify_popup(const char *text) {
	assert(tr(text) != text);
	popups++;
}
bool power_screen_is_on(void) { return true; }
void power_pause_in_standby(lv_timer_t *timer) { assert(timer == beat); }
static bool (*double_press)(bool);
void power_set_double_press_hook(bool (*hook)(bool)) { double_press = hook; }
bool display_get_rotated(void) { return upside_down; }
void thread_be_low_priority(const char *name) { (void)name; }
bool wifi_get_enabled(void) { return true; }
void wifi_get_status(wifi_status_t *out) {
	memset(out, 0, sizeof(*out));
	out->state = WIFI_STATE_CONNECTED;
	out->bars = 3;
}
bool bluetooth_get_enabled(void) { return true; }
bt_state_t bluetooth_get_state(void) { return BT_STATE_ON; }

// Lengths: three minutes and the number of the song in seconds.
static atomic_int decoders;
decode_format_t decode_detect_format(const char *path) {
	(void)path;
	return DECODE_FORMAT_FLAC;
}
decoder_t *decoder_open(const char *path, decode_format_t format) {
	(void)format;
	int *d = malloc(sizeof(int));
	*d = atoi(strrchr(path, '/') + 1);
	atomic_fetch_add(&decoders, 1);
	return (decoder_t *)(void *)d;
}
uint64_t decoder_total_pcm_frames(const decoder_t *dec) { return (uint64_t)(180 + *(const int *)(const void *)dec) * 44100; }
int decoder_sample_rate(const decoder_t *dec) { return dec ? 44100 : 0; }
void decoder_close(decoder_t *dec) {
	free(dec);
	atomic_fetch_sub(&decoders, 1);
}

// ---------------------------------------------------------------------------
// The glass
// ---------------------------------------------------------------------------

static uint16_t glass[W * H] __attribute__((aligned(64)));
static uint16_t captured[W * H];
static bool can_capture = true;
uint16_t *display_capture_frame(int *w, int *h) {
	*w = W;
	*h = H;
	memcpy(captured, glass, sizeof(glass));
	return can_capture ? captured : NULL;
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px) {
	(void)area;
	(void)px;
	lv_display_flush_ready(disp);
}

static void pass(int ms) {
	for (; ms > 0; ms -= 10) {
		lv_tick_inc(10);
		lv_timer_handler();
	}
}

// As it is looked at: 320 across, 240 down.
static uint16_t seen(int x, int y) { return upside_down ? glass[(H - 1 - x) * W + y] : glass[x * W + W - 1 - y]; }

static lv_point_t pen_at;
static bool pen_down;
static void pen_cb(lv_indev_t *indev, lv_indev_data_t *data) {
	(void)indev;
	data->point = pen_at;
	data->state = pen_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void pen_to(int x, int y) { pen_at = upside_down ? (lv_point_t){y, H - 1 - x} : (lv_point_t){W - 1 - y, x}; }
static void drag(int x1, int y1, int x2, int y2, int ms) {
	pen_to(x1, y1);
	pen_down = true;
	pass(40);
	for (int t = 0; t <= ms; t += 30) {
		pen_to(x1 + (x2 - x1) * t / ms, y1 + (y2 - y1) * t / ms);
		pass(30);
	}
	pen_to(x2, y2);
	pen_down = false;
	pass(40);
}
static void tap(int x, int y) { drag(x, y, x, y, 30); }

static bool near(uint16_t a, uint16_t b, int by) {
	return LV_ABS((a >> 11) - (b >> 11)) <= by && LV_ABS((a >> 5 & 63) - (b >> 5 & 63)) <= 2 * by &&
		   LV_ABS((a & 31) - (b & 31)) <= by;
}

static void closed_for_good(void) {
	assert(!is_open && !frame && big_bytes == 0 && lv_obj_is_hidden(root) && lv_timer_get_paused(beat));
	assert(indexes_open <= 1); // the list of albums is kept
	for (int i = 0; i < COVERLOADER_SLOTS; i++) {
		assert(!asked_for[i]);
	}
	for (int i = 0; atomic_load(&decoders) && i < 200; i++) {
		usleep(5000);
	}
	assert(!atomic_load(&decoders));
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

#ifndef OWN_COVERS
static void test_places(void) {
	coverflow_show();
	pass(1200);
	coverflow_turn(true);
	for (int i = 0; i < 4; i++) {
		pass(300);
		coverflow_turn(true);
	}
	pass(1500);
	assert(target == 5 && pos == 5);

	// The one in the middle, pixel for pixel, and its reflection.
	uint16_t middle = rgb(cover_rgb(5)), white = 0xffff;
	assert(seen(96, 41) == middle && seen(223, 168) == middle && seen(96, 168) == middle && seen(223, 41) == middle);
	assert(seen(160, 40) == white && seen(95, 45) == white && seen(224, 45) == white);
	assert(near(seen(160, 169), pale(middle, MIRROR_TOP), 1) && seen(160, 169 + MIRROR_H) == white);
	assert(near(seen(160, 190), pale(middle, mirror_share(21)), 1));

	// Three on either side, 28 apart, all of one shape and the near ones in front.
	for (int i = 1; i <= 3; i++) {
		uint16_t left = rgb(cover_rgb(5 - i)), right = rgb(cover_rgb(5 + i));
		int x = 56 - 28 * (i - 1);
		assert(near(seen(x + 2, 100), left, 1) && near(seen(319 - x - 2, 100), right, 1));
		if (x > 1) {
			assert(!near(seen(x - 1, 100), left, 1) && !near(seen(320 - x, 100), right, 1));
		}
		// The outer edge: 131 high, and lower further in.
		int top = 0, foot = 239;
		while (!near(seen(x + 2, top), left, 1)) top++;
		while (!near(seen(x + 2, foot), pale(left, MIRROR_TOP), 1) && foot > 120) foot--;
		assert(LV_ABS(top - 40) <= 1);
		int inner = 0;
		while (!near(seen(x + 25, inner), left, 1)) inner++;
		assert(inner - top >= 9 && inner - top <= 12);
	}
	assert(seen(90, 50) == white); // above the slope of the nearest
	assert(seen(160, 10) != white && seen(160, 24) == white && seen(160, 239) == white);

	// A cover that is missing is a plain card, one that is narrow is filled.
	coverflow_turn(true);
	pass(700);
	coverflow_turn(true);
	pass(700);
	coverflow_turn(true);
	pass(1000);
	assert(target == 8 && seen(97, 42) == rgb(cover_rgb(8)) && seen(222, 167) == rgb(cover_rgb(8)));
	coverflow_turn(true);
	pass(1000);
	assert(target == 9 && seen(97, 42) == blank_px[COVER + 1]);
	coverflow_close(true);
	pass(LEAVE_MS + 50);
	closed_for_good();
}

static void test_way_in(void) {
	// Out of Now Playing the first frame is that page, its picture included, and
	// the picture ends up where the cover is.
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			glass[y * W + x] = rgb(y < ART_Y + 118 ? 0x203040 : 0xc08040);
		}
	}
	snprintf(state_now.current_file, sizeof(state_now.current_file), "/m/12/4.flac");
	sheet_up = true;
	assert(coverflow_show() && enter == ENTER_PLAYER && target == 12);
	lv_refr_now(NULL);
	for (int y = 2; y < H - 2; y += 3) {
		for (int x = 2; x < W - 2; x += 3) {
			if (y > ART_Y && y < ART_Y + IPODVIEW_ART && LV_ABS(y - ART_Y - 118) > 3) {
				assert(near(glass[y * W + x], captured[y * W + x], 1));
			}
		}
	}
	coverflow_turn(true); // not while it comes in
	pass(ENTER_MS + 300);
	assert(target == 12 && enter == ENTER_NONE && seen(160, 100) == rgb(cover_rgb(12)) && seen(96, 41) == rgb(cover_rgb(12)));

	// The song that was playing is marked on the back, and chosen again it pauses.
	coverflow_select();
	pass(900);
	assert(mode == MODE_LIST && !flipping && playing_track == 4 && chosen == 0);
	for (int i = 0; i < 4; i++) {
		coverflow_turn(true);
		pass(250);
	}
	coverflow_select();
	assert(chosen == 4 && toggles == 1 && played == -1);
	coverflow_close(false);
	sheet_up = false;
	closed_for_good();

	// From a page it fades in, without one to copy it is simply there.
	assert(coverflow_show() && enter == ENTER_PAGE);
	pass(600);
	coverflow_close(false);
	can_capture = false;
	assert(coverflow_show() && enter == ENTER_NONE && target == 12);
	coverflow_close(false);
	can_capture = true;

	// Nothing playing, or something that is not in the library: the first one.
	snprintf(state_now.current_file, sizeof(state_now.current_file), "/elsewhere.flac");
	assert(coverflow_show() && target == 0);
	coverflow_close(false);
	state_now.current_file[0] = '\0';
	assert(coverflow_show() && target == 0);
	coverflow_close(false);
}
#endif

static void test_keys(void) {
	assert(coverflow_show());
	pass(600);

	// A press is an album, and two quick ones two; none beyond either end.
	coverflow_turn(false);
	pass(300);
	assert(target == 0 && pos == 0);
	coverflow_turn(true);
	pass(300);
	assert(target == 1);
	coverflow_turn(true);
	pass(120);
	coverflow_turn(true);
	pass(1200);
	assert(target == 3 && pos == 3 && caption.index == 3);
	assert((int32_t)(letter_until - lv_tick_get()) <= 0);

	// Held, a thousand albums are a matter of seconds, a letter says where, and
	// letting go stops it there and then.
	albums_there = ALBUMS_MAX;
	stale = true;
	pass(1100);
	assert(!is_open); // the library has changed underneath
	stale = false;
	library_index_close(albums);
	albums = NULL;
	assert(coverflow_show());
	pass(600);
	int presses = 0;
	while (target < ALBUMS_MAX - 1) {
		int was = target;
		coverflow_turn(true);
		pass(80);
		presses++;
		assert(target > was && target - was <= 12 && (presses > 4 || target - was == 1));
		assert(presses < 8 || letter_mask.a);
	}
	assert(presses * 80 < 13000 && presses > 20);
	assert((int32_t)(letter_until - lv_tick_get()) > 0);
	pass(1500);
	assert(pos == (float)target && letter_shown == '#' && caption.index == ALBUMS_MAX - 1);
	pass(LETTER_MS);
	assert(lv_timer_get_paused(beat) || beat->period >= MARQUEE_MS); // at rest
	coverflow_turn(false); // the other way starts slowly again
	assert(target == ALBUMS_MAX - 2);
	pass(300);
	coverflow_close(false);
	albums_there = 40;
	library_index_close(albums);
	albums = NULL;

	// Play turns it over, and the keys then go through the songs, which scroll.
	assert(coverflow_show());
	pass(600);
	coverflow_turn(true);
	coverflow_select(); // at once: the one that is on its way
	pass(1500);
	assert(mode == MODE_LIST && !flipping && target == 1 && track_count == SONGS);
	for (int i = 0; i < SONGS + 3; i++) {
		coverflow_turn(true);
		pass(80);
	}
	assert(chosen == SONGS - 1 && top_row == SONGS - ROWS_SEEN && target == 1);
	pass(300);
	for (int i = 0; i < 3; i++) {
		coverflow_turn(false);
		pass(80);
	}
	assert(chosen == SONGS - 4 && top_row == SONGS - ROWS_SEEN);

	// Played: the list stays, and marks it.
	played = -1;
	coverflow_select();
	pass(400);
	assert(played == SONGS - 4 && mode == MODE_LIST && playing_track == SONGS - 4);
	assert(album_number(queue_album) == 1 && strchr(queue_album, LIBRARY_ALBUM_KEY_SEP));
	for (int i = 0; lengths_wait() && i < 200; i++) {
		usleep(5000);
	}
	pass(200);
	assert(seconds_of(3) == 183);

	// Back to the covers, and then to the page.
	coverflow_back();
	pass(900);
	assert(mode == MODE_COVERS && !flipping && !tracks && is_open);
	coverflow_back();
	assert(is_open);
	pass(LEAVE_MS + 50);
	closed_for_good();
}

// However long the songs take to be read, the cover is seen to turn: both ways,
// and a frame that comes late does not end it.
static void test_turning(void) {
	static const int READING[] = {0, 20, 300, 2000};
	for (int i = 0; i < 4; i++) {
		reading_ms = READING[i];
		coverflow_show();
		pass(ENTER_MS + 300);
		for (int way = 0; way < 2; way++) {
			if (way) {
				coverflow_back();
			} else {
				coverflow_select();
			}
			int steps = 0;
			float last = way ? 1.0f : 0.0f;
			pass(10);
			assert(flipping && mode == (way ? MODE_COVERS : MODE_LIST));
			for (int ms = 0; flipping && ms < 3000; ms += 10) {
				if (i == 3 && steps == 2) {
					lv_tick_inc(400);
				}
				pass(10);
				if (flip != last) {
					assert(way ? flip < last : flip > last);
					assert(LV_ABS(flip - last) < 0.35f);
					last = flip;
					steps++;
				}
			}
			assert(!flipping && steps > 15 && last == (way ? 0.0f : 1.0f));
			pass(300);
			assert(way || lengths);
		}
		coverflow_close(true);
		pass(LEAVE_MS + 50);
		closed_for_good();
	}
	reading_ms = 0;
}

static void test_finger(void) {
	state_now.current_file[0] = '\0';
	assert(coverflow_show() && target == 0);
	pass(600);
	drag(250, 100, 250 - 56 * 3, 100, 900);
	pass(1000);
	assert(target >= 3 && target <= 4);
	int was = target;
	drag(250, 100, 50, 100, 120); // a flick goes on
	pass(1500);
	assert(target > was + 4);
	was = target;
	tap(300, 100); // one of those at the side comes to the middle
	pass(1000);
	assert(target == was + 2 || target == was + 3);
	was = target;
	tap(40, 100);
	pass(1000);
	assert(target < was && mode == MODE_COVERS);

	tap(160, 100);
	pass(1000);
	assert(mode == MODE_LIST);
	played = -1;
	tap(160, PANEL_Y + HEAD_H + 2 * ROW_H + 10);
	assert(played == 2 && chosen == 2);
	drag(160, 200, 160, 80, 600);
	pass(200);
	assert(top_row == 5 && played == 2 && mode == MODE_LIST);
	played = -1;
	tap(160, PANEL_Y + HEAD_H + 10);
	assert(played == 5);
	tap(10, 120); // beside it
	pass(1000);
	assert(mode == MODE_COVERS && is_open);
	drag(160, 200, 160, 80, 300);
	pass(300);
	closed_for_good();
}

static void test_power_button(void) {
	assert(double_press);
	suspends = resumes = 0;
	state_now.current_file[0] = '\0';
	assert(double_press(false) && is_open && suspends == 1);
	pass(600);
	assert(double_press(false));
	pass(400);
	assert(resumes == 1);
	closed_for_good();

	// From the dark: no way in to be watched, and the lock screen out of the way.
	saver_up = true;
	assert(double_press(true) && is_open && enter == ENTER_NONE && !saver_up);
	pass(100);
	coverflow_turn(true);
	pass(600);
	saver_up = true;
	assert(double_press(true) && is_open && target == 0); // still there, and begun afresh
	panel_open = true;
	assert(double_press(false));
	panel_open = false;
	pass(400);
	closed_for_good();

	// Not over an alarm, nor without anything to show.
	popups = 0;
	ringing = true;
	assert(!double_press(false) && !is_open);
	ringing = false;
	card = false;
	assert(!double_press(true) && popups == 0 && !double_press(false) && popups == 1);
	card = true;
	albums_there = 0;
	assert(!coverflow_show() && popups == 2);
	albums_there = 1;
	assert(coverflow_show());
	pass(600);
	coverflow_turn(true);
	coverflow_turn(false);
	pass(300);
	assert(target == 0);
	coverflow_close(false);
	albums_there = 40;

	// The pull has its own switch.
	assert(!coverflow_drag_begin());
	coverflow_set_enabled(true);
	assert(coverflow_drag_begin());
	coverflow_drag_update(-30);
	coverflow_drag_end();
	assert(!is_open && coverflow_drag_begin());
	coverflow_drag_update(-130);
	coverflow_drag_end();
	assert(is_open);
	coverflow_close(false);
	coverflow_set_enabled(false);
}

static void setup(const char *languages) {
	char dir[] = "/tmp/sonix-coverflow-XXXXXX", path[256];
	assert(mkdtemp(dir));
	snprintf(path, sizeof(path), "%s/device_config.ini", dir);
	(void)config_init(path);
	font_ui_14 = lv_font_montserrat_14;
	lv_init();
	lv_display_t *disp = lv_display_create(W, H);
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
	lv_display_set_buffers(disp, glass, NULL, sizeof(glass), LV_DISPLAY_RENDER_MODE_DIRECT);
	lv_display_set_flush_cb(disp, flush_cb);
	lv_indev_t *pen = lv_indev_create();
	lv_indev_set_type(pen, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(pen, pen_cb);
	lang_init(languages);
	assert(lang_set("English"));
	faces_make();
	snprintf(long_name, sizeof(long_name), "%s", "A name that goes on and on, much further than the picture is wide, and then some");
	snprintf(state_now.battery_percent, sizeof(state_now.battery_percent), "80");
	static gui_config_t cfg = {.screen_width = W, .screen_height = H};
	coverflow_init(&cfg);
}

#ifndef OWN_FACES
int main(int argc, char **argv) {
	assert(argc > 1);
	setup(argv[1]);
	for (int way = 0; way < 2; way++) {
		upside_down = way;
		test_places();
		if (!upside_down) {
			test_way_in();
		}
		in_cache = !in_cache;
		test_keys();
		test_turning();
		test_finger();
		test_power_button();
	}
	puts("coverflow: all tests passed");
	return 0;
}
#endif
