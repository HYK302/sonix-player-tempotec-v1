#include "streampage.h"

#include <stdio.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/wireless/wifisettings.h"
#include "src/system/core/lang.h"
#include "src/system/net/wifi.h"
#include "src/system/streaming/radio.h"

lv_obj_t *stream_screen;

// The stations. `label` is the row's name, a tag of the language files; `name`
// is what the player shows while it is on. The address is the stream itself,
// not the station's web page: MP3, AAC or FLAC. SomaFM's are its .pls files,
// the addresses it promises not to change; the servers inside them do.
//
// `gain_db` brings them all to -17 LUFS, the level of the quietest, so that
// going from one to another does not call for the volume keys. Only ever down:
// nothing can clip. Each was measured over 20 minutes (ITU-R BS.1770, gated)
// in December 2026; a station that changes its processing needs a new figure.
static const struct {
	const char *label;
	const char *name;
	const char *url;
	const char *codec;
	int bitrate;
	float gain_db;
} STATIONS[] = {
	{"eq_classical", "The Classical Station",
	 "http://playerservices.streamtheworld.com/api/livestream-redirect/WCPE_FM.mp3", "MP3", 128, -1.1f},
	{"eq_jazz", "Jazz24", "http://knkx-live-a.edge.audiocdn.com/6285_128k", "MP3", 128, 0.0f},
	{"stream_rock_pop", "Radio Paradise", "http://stream.radioparadise.com/mp3-192", "MP3", 192, -8.2f},
	{"stream_soul_funk", "SomaFM Seven Inch Soul", "http://somafm.com/7soul.pls", "MP3", 128, -5.3f},
	{"stream_chillout", "SomaFM Groove Salad", "http://somafm.com/groovesalad.pls", "MP3", 128, -1.2f},
	{"stream_lo_fi", "FluxFM ChillHop", "http://channels.fluxfm.de/chillhop/externalembedflxhp/stream.mp3", "MP3", 320, -7.2f},
	{"stream_ambient", "SomaFM Drone Zone", "http://somafm.com/dronezone.pls", "MP3", 128, -3.0f},
};
#define STATION_COUNT ((int)(sizeof(STATIONS) / sizeof(STATIONS[0])))

static lv_obj_t *station_rows[STATION_COUNT];
static lv_obj_t *wifi_notice;
static lv_obj_t *wifi_row;

static bool wifi_is_connected(void) {
	wifi_status_t status;
	wifi_get_status(&status);
	return status.state == WIFI_STATE_CONNECTED && status.ip[0] != '\0';
}

static bool station_is_loaded(int index) {
	radio_station_t now;
	return radio_current_station(&now) && strcmp(now.url, STATIONS[index].url) == 0;
}

// The stations while there is a network, the way to the Wi-Fi settings while
// there is not; and the mark on the one that is on.
static void refresh(void) {
	bool connected = wifi_is_connected();
	lv_obj_set_hidden(wifi_notice, connected);
	lv_obj_set_hidden(wifi_row, connected);
	for (int i = 0; i < STATION_COUNT; i++) {
		lv_obj_set_hidden(station_rows[i], !connected);
		settingsrow_chevron_active(station_rows[i], station_is_loaded(i) && radio_is_playing());
	}
}

static void poll_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == stream_screen) {
		refresh();
	}
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	refresh();
}

static void station_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	int index = (int)(intptr_t)lv_event_get_user_data(e);

	// Already on: only show it, rather than cut it off to connect again.
	bool ok = true;
	if (!station_is_loaded(index)) {
		radio_station_t station;
		memset(&station, 0, sizeof(station));
		snprintf(station.name, sizeof(station.name), "%s", STATIONS[index].name);
		snprintf(station.url, sizeof(station.url), "%s", STATIONS[index].url);
		snprintf(station.codec, sizeof(station.codec), "%s", STATIONS[index].codec);
		station.bitrate = STATIONS[index].bitrate;
		station.gain_db = STATIONS[index].gain_db;
		ok = radio_play(&station);
	} else if (!radio_is_playing()) {
		ok = radio_resume();
	}

	if (!ok) {
		gui_notify_popup("radio_cannot_start_the_station");
		return;
	}
	player_refresh_now_playing();
	player_sheet_open(true);
}

static void wifi_row_cb(lv_event_t *e) {
	(void)e;
	switch_screen(wifisettings_screen);
}

void streampage_init(gui_config_t *cfg) {
	lv_obj_t *page = settingsrow_page(stream_screen, cfg, "stream");
	player_sheet_attach_drag(page, true);

	wifi_notice = lv_label_create(page);
	lv_label_set_text(wifi_notice, tr("enable_wi_fi_first"));
	lv_label_set_long_mode(wifi_notice, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(wifi_notice, lv_pct(100));
	lv_obj_add_style(wifi_notice, &theme_style_text, 0);
	lv_obj_set_style_text_font(wifi_notice, &font_ui_22, 0);
	lv_obj_set_style_text_align(wifi_notice, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_pad_ver(wifi_notice, 8, 0);
	wifi_row = settingsrow_add(page, "wi_fi_settings", NULL, wifi_row_cb, NULL);

	for (int i = 0; i < STATION_COUNT; i++) {
		station_rows[i] = settingsrow_add(page, STATIONS[i].label, NULL, station_cb, (void *)(intptr_t)i);
		settingsrow_add_accent_icon(station_rows[i], &icon_radio_player);
	}

	refresh();
	lv_obj_add_event_cb(stream_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	// The Wi-Fi and the station both change while the page is open.
	lv_timer_create(poll_cb, 1000, NULL);
}
