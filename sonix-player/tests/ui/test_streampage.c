// The Stream pages, pressed as a finger would: every genre opened and every
// station in it started. A station started, shown again
// without a new connection, resumed after a stop, and the way to the Wi-Fi
// settings while there is no network. Every theme and every language.
//
//     test_streampage <language dir> [prefix for .ppm screenshots]
//
// Real: streampage.c with its list, the rows, theme, icons and translations.
// Fake: the radio, the Wi-Fi and page navigation.

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lvgl/lvgl.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/streaming/streampage.c"
#include "src/gui/wireless/wifisettings.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/net/wifi.h"
#include "src/system/streaming/radio.h"

static bool online = true, loaded, playing, refuse;
static int plays, resumes, sheets, popups;
static radio_station_t station;
void wifi_get_status(wifi_status_t *out) {
	memset(out, 0, sizeof(*out));
	if (online) {
		out->state = WIFI_STATE_CONNECTED;
		snprintf(out->ip, sizeof(out->ip), "10.0.0.2");
	}
}
bool radio_play(const radio_station_t *s) {
	if (refuse) {
		return false;
	}
	station = *s;
	plays++;
	return loaded = playing = true;
}
bool radio_resume(void) {
	resumes++;
	return playing = true;
}
bool radio_is_playing(void) { return playing; }
bool radio_current_station(radio_station_t *out) {
	*out = station;
	return loaded;
}

lv_obj_t *wifisettings_screen;
void switch_screen(lv_obj_t *screen) { lv_screen_load(screen); }
void switcher_attach_back_gesture(lv_obj_t *obj) { (void)obj; }
void switcher_mark_fresh_start(lv_obj_t *obj) { (void)obj; }
bool switcher_back_drag_active(void) { return false; }
void player_sheet_attach_drag(lv_obj_t *obj, bool opening) { (void)obj; (void)opening; }
static bool dragging;
bool player_sheet_drag_active(void) { return dragging; }
void player_refresh_now_playing(void) {}
void player_sheet_open(bool animated) { (void)animated; sheets++; }
void gui_notify_popup(const char *text) { (void)text; popups++; }
void bootlogo_set(int choice, bool dark) { (void)choice; (void)dark; }
bool bootpic_present(void) { return false; }
void fonts_register_change(void (*cb)(void)) { (void)cb; }
int fonts_text_size(void) { return FONTS_TEXT_NORMAL; }

lv_font_t font_ui_14, font_ui_16, font_ui_18, font_ui_20, font_ui_20_bold, font_ui_22, font_ui_22_bold, font_ui_24,
	font_ui_24_bold, font_ui_26, font_ui_28, font_ui_32;

static uint32_t framebuffer[240 * 320];
static const char *shot_prefix;
static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px) {
	(void)area;
	(void)px;
	lv_display_flush_ready(disp);
}
static void pass(int ms) {
	for (; ms > 0; ms -= 50) {
		lv_tick_inc(50);
		lv_timer_handler();
	}
}
static void shot(const char *name) {
	pass(100);
	if (!shot_prefix) {
		return;
	}
	char path[512];
	snprintf(path, sizeof(path), "%s%s.ppm", shot_prefix, name);
	FILE *f = fopen(path, "wb");
	assert(f);
	fprintf(f, "P6\n240 320\n255\n");
	for (int i = 0; i < 240 * 320; i++) {
		uint8_t rgb[3] = {(uint8_t)(framebuffer[i] >> 16), (uint8_t)(framebuffer[i] >> 8), (uint8_t)framebuffer[i]};
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

// The label with this text whose parents all show, inside the panel once the
// list is scrolled to it.
static lv_obj_t *seen(lv_obj_t *root, const char *text) {
	if (lv_obj_is_hidden(root)) {
		return NULL;
	}
	if (lv_obj_check_type(root, &lv_label_class) && !strcmp(lv_label_get_text(root), text)) {
		lv_area_t a;
		lv_obj_update_layout(root);
		lv_obj_scroll_to_view_recursive(root, LV_ANIM_OFF);
		lv_obj_get_coords(root, &a);
		assert(a.x1 >= 0 && a.x2 < 240 && a.y1 >= 0 && a.y2 < 320);
		return root;
	}
	for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++) {
		lv_obj_t *found = seen(lv_obj_get_child(root, (int32_t)i), text);
		if (found) {
			return found;
		}
	}
	return NULL;
}
static void press(const char *tag) { // on the page that is up
	lv_obj_t *label = seen(lv_screen_active(), tr(tag));
	if (!label) {
		fprintf(stderr, "\"%s\" is not there; the rows say", tag);
		for (int i = 0; i < genres[open_genre].count; i++) fprintf(stderr, " \"%s\"", lv_label_get_text(settingsrow_name_label(station_rows[i])));
		shot("missing");
	}
	assert(label);
	lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_CLICKED, NULL);
}

int main(int argc, char **argv) {
	assert(argc > 1);
	shot_prefix = argc > 2 ? argv[2] : NULL;
	char dir[] = "/tmp/sonix-streampage-XXXXXX";
	assert(mkdtemp(dir));
	char path[256];
	snprintf(path, sizeof(path), "%s/device_config.ini", dir);
	config_init(path);
	config_set("ui", "language", "English");
	lang_init(argv[1]);
	assert(lang_set("English"));

	font_ui_14 = font_ui_16 = font_ui_18 = font_ui_20 = font_ui_20_bold = lv_font_montserrat_14;
	font_ui_22 = font_ui_22_bold = font_ui_24 = font_ui_24_bold = font_ui_26 = lv_font_montserrat_16;
	font_ui_28 = font_ui_32 = lv_font_montserrat_20;
	lv_init();
	lv_display_t *disp = lv_display_create(240, 320);
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(disp, framebuffer, NULL, sizeof(framebuffer), LV_DISPLAY_RENDER_MODE_DIRECT);
	lv_display_set_flush_cb(disp, flush_cb);
	theme_init();
	theme_set_kind(THEME_KIND_LIGHT);

	gui_config_t cfg = {.screen_width = 240, .screen_height = 320, .padding = 6, .top_bar_height = 24, .sd_root_path = dir};
	stream_screen = lv_obj_create(NULL);
	streamgenre_screen = lv_obj_create(NULL);
	wifisettings_screen = lv_obj_create(NULL);
	streampage_init(&cfg);
	switch_screen(stream_screen);
	assert(!strcmp(tr("stream"), "Stream") && seen(stream_screen, "Stream") && seen(stream_screen, "Classical"));
	assert(!seen(stream_screen, tr("wi_fi_settings")));

	// A drag that ends on the row is not a press.
	dragging = true;
	press("eq_classical");
	assert(lv_screen_active() == stream_screen);
	dragging = false;
	press("eq_classical");
	assert(lv_screen_active() == streamgenre_screen && seen(streamgenre_screen, "Classical") && !plays);
	const char *const wcpe = "WCPE The Classical Station";
	dragging = true;
	press(wcpe);
	dragging = false;
	assert(!plays && !sheets);

	press(wcpe);
	assert(plays == 1 && sheets == 1 && !strcmp(station.name, wcpe));
	assert(!strncmp(station.url, "http://", 7) && !station.uuid[0]);
	press(wcpe); // on already: the player opens, nothing is cut off
	assert(plays == 1 && resumes == 0 && sheets == 2);
	playing = false;
	press(wcpe);
	assert(plays == 1 && resumes == 1 && sheets == 3);
	loaded = playing = false;
	refuse = true;
	press(wcpe);
	assert(popups == 1 && sheets == 3);
	refuse = false;

	// Every genre has its own heading and only its own stations, and each row
	// starts its own, in place of the one before. The mark is on both.
	assert(STATION_COUNT == 63 && genre_count == 26);
	int before = 0, asked = 0;
	for (int g = 0; g < genre_count; g++) {
		switch_screen(stream_screen);
		const char *genre = STATIONS[genres[g].first].genre;
		press(genre);
		assert(lv_screen_active() == streamgenre_screen && !strcmp(lv_label_get_text(genre_title), tr(genre)));
		assert(lv_obj_get_scroll_y(genre_list) == 0 && genres[g].first == before && genres[g].count > 0);
		for (int other = 0; other < g; other++) assert(strcmp(STATIONS[genres[other].first].genre, genre) != 0); // all together
		for (int i = 0; i < GENRE_STATIONS_MAX; i++) assert(lv_obj_is_hidden(station_rows[i]) == (i >= genres[g].count));
		for (int i = 0; i < genres[g].count; i++, before++) {
			plays = 0;
			press(STATIONS[before].name);
			assert(plays == 1 && !strcmp(station.name, STATIONS[before].name) && !strcmp(station.url, STATIONS[before].url));
			assert(!strncmp(station.url, "http", 4) && !strchr(station.url, ' ') && !station.uuid[0]);
			assert(!strcmp(station.codec, strstr(station.url, "flac") ? "FLAC" : "MP3"));
			assert(station.gain_db <= 12.0f && station.gain_db >= -12.0f); // what radio.c allows
			// FIP, France Musique and Radio Paradise leave the songs out of the stream.
			bool silent = strstr(station.url, "radiofrance.fr") || strstr(station.url, "radioparadise.com");
			assert(silent == (station.titles_url[0] != '\0') && strlen(station.titles_url) < sizeof(station.titles_url) - 1);
			asked += silent;
			for (int other = 0; other < before; other++) assert(strcmp(STATIONS[other].url, station.url) != 0);
			press(STATIONS[before].name);
			assert(plays == 1);
			pass(1100);
			for (int k = 0; k < STATION_COUNT; k++) assert(station_is_loaded(k) == (k == before));
		}
	}
	assert(asked == 14);
	assert(before == STATION_COUNT);
	loaded = playing = false;

	// The network gone behind an open genre.
	online = false;
	pass(1100);
	assert(lv_obj_get_scroll_y(genre_page) == 0 && lv_obj_get_scroll_y(genre_list) == 0); // or the way out is off the top
	assert(!seen(streamgenre_screen, STATIONS[STATION_COUNT - 1].name) && seen(streamgenre_screen, tr("enable_wi_fi_first")));
	online = true;
	pass(1100);
	assert(seen(streamgenre_screen, STATIONS[STATION_COUNT - 1].name));
	switch_screen(stream_screen);

	online = false;
	pass(1100);
	assert(!seen(stream_screen, tr("eq_classical")) && seen(stream_screen, tr("enable_wi_fi_first")));
	press("wi_fi_settings");
	assert(lv_screen_active() == wifisettings_screen);
	online = true;
	switch_screen(stream_screen);
	assert(seen(stream_screen, tr("eq_classical")));

	for (int kind = THEME_KIND_DARK; kind < THEME_KIND_CUSTOM; kind++) {
		theme_set_kind((theme_kind_t)kind);
		char name[32];
		snprintf(name, sizeof(name), "stream-%d", kind);
		switch_screen(stream_screen);
		press("eq_jazz");
		press("TSF Jazz Paris");
		pass(1100);
		lv_obj_scroll_to_y(genre_list, 0, LV_ANIM_OFF);
		shot(name);
		switch_screen(stream_screen);
		seen(stream_screen, tr("eq_jazz"));
		snprintf(name, sizeof(name), "streamend-%d", kind);
		shot(name);
		loaded = playing = online = false;
		pass(1100);
		snprintf(name, sizeof(name), "offline-%d", kind);
		shot(name);
		online = true;
		pass(1100);
	}

	const char *names[16];
	int languages = lang_list(names, 16);
	assert(languages == 12);
	for (int i = 0; i < languages; i++) {
		char name[64];
		snprintf(name, sizeof(name), "%s", names[i]);
		switch_screen(wifisettings_screen);
		assert(lang_set(name)); // on another page, as it is done
		switch_screen(stream_screen);
		assert(strcmp(tr("stream"), "stream") != 0);
		online = true;
		pass(1100);
		assert(seen(stream_screen, tr("stream")));
		for (int g = 0; g < genre_count; g++) {
			if (!seen(stream_screen, tr(STATIONS[genres[g].first].genre)))
				fprintf(stderr, "%s: %s is \"%s\", the row says \"%s\"\n", lang_current(), STATIONS[genres[g].first].genre,
						tr(STATIONS[genres[g].first].genre), lv_label_get_text(settingsrow_name_label(genres[g].row)));
			assert(tr(STATIONS[genres[g].first].genre)[0] && seen(stream_screen, tr(STATIONS[genres[g].first].genre)));
			assert(!strstr(tr(STATIONS[genres[g].first].genre), "_"));
		}
		online = false;
		pass(1100);
		assert(seen(stream_screen, tr("enable_wi_fi_first")) && seen(stream_screen, tr("wi_fi_settings")));
		assert(lang_list(names, 16) == languages);
	}

	lv_deinit();
	unlink(path);
	rmdir(dir);
	printf("PASS stream page\n");
	return 0;
}
