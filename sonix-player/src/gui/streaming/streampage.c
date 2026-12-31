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

// The stations, those of a genre together. `genre` is a tag of the language files
// or, where there is none, the name itself. The address is the stream itself, not
// the station's web page: MP3, AAC or FLAC, and without TLS where the station has
// it so, which costs the player less. SomaFM's are its .pls files, the addresses
// it promises not to change; the servers inside them do.
//
// `gain_db` brings them to one loudness, by forty minutes of each: -18 LUFS, which
// is where ReplayGain puts the music on the card, so that going from one to another
// does not call for the volume keys. A station that is raised keeps its peaks from
// clipping, see replaygain_raise_q15_s16(). One gain cannot even out the songs of a
// station that does not do so itself.
#define RADIO_FRANCE(id) "https://api.radiofrance.fr/livemeta/live/" #id "/transistor_musical_player"
#define RADIO_PARADISE(channel) "http://api.radioparadise.com/api/now_playing?chan=" #channel
static const struct {
	const char *genre;
	const char *name;
	const char *url;
	const char *codec;
	int bitrate; // 0: not fixed
	float gain_db;
	const char *titles; // see radio_station_t; NULL where the stream names its songs
} STATIONS[] = {
	{"Eclectic", "Radio Paradise Main", "http://stream.radioparadise.com/flac",
	 "FLAC", 0, -4.0f, RADIO_PARADISE(0)},
	{"Eclectic", "Radio Paradise Mellow", "http://stream.radioparadise.com/mellow-flac",
	 "FLAC", 0, -4.0f, RADIO_PARADISE(1)},
	{"Eclectic", "Radio Calico", "https://stream.radio-calico.com/calico.mp3", "MP3", 192, -2.7f},
	{"Eclectic", "FIP Main", "http://icecast.radiofrance.fr/fip-midfi.mp3",
	 "MP3", 128, -1.7f, RADIO_FRANCE(7)},
	{"Eclectic", "Naim Radio", "http://mscp3.live-streams.nl:8360/flac.flac", "FLAC", 0, -6.8f},
	{"Eclectic", "Linn Radio", "http://radio.linn.co.uk:8003/autodj", "MP3", 320, -5.6f},

	{"eq_rock", "Radio Paradise Rock", "http://stream.radioparadise.com/rock-flac",
	 "FLAC", 0, -3.9f, RADIO_PARADISE(2)},
	{"eq_rock", "FIP Rock", "http://icecast.radiofrance.fr/fiprock-midfi.mp3",
	 "MP3", 128, -0.9f, RADIO_FRANCE(64)},
	{"eq_rock", "Classic Rock Florida HD", "http://vip2.fastcast4u.com/proxy/classicrockdoug?mp=/1",
	 "MP3", 128, -11.8f},

	{"Indie", "BAGeL Radio", "http://ais-sa3.cdnstream1.com/2606_128.mp3", "MP3", 128, -2.1f},
	{"Indie", "SomaFM Indie Pop Rocks", "http://somafm.com/indiepop.pls", "MP3", 128, -5.8f},

	{"Progressive", "Delicious Agony Prog Rock", "http://deliciousagony.streamguys1.com/", "MP3", 0, -7.3f},
	{"Progressive", "Morow Prog Rock", "http://stream.morow.com:8080/morow_med.mp3", "MP3", 128, -7.2f},
	{"Progressive", "Progzilla Radio", "https://listen.progzilla.com/listen/progzilla/live", "MP3", 320, -2.0f},

	{"Metal", "SomaFM Metal Detector", "http://somafm.com/metal.pls", "MP3", 128, -9.8f},
	{"Metal", "FIP Metal", "http://icecast.radiofrance.fr/fipmetal-midfi.mp3",
	 "MP3", 128, -1.6f, RADIO_FRANCE(77)},

	{"70s", "SomaFM Left Coast 70s", "http://somafm.com/seventies320.pls", "MP3", 320, -2.0f},

	{"80s", "SomaFM Underground 80s", "http://somafm.com/u80s256.pls", "MP3", 256, -5.1f},
	{"80s", "181.FM Awesome 80s", "http://listen.181fm.com/181-awesome80s_128k.mp3", "MP3", 128, -5.7f},

	{"90s", "181.FM Star 90s", "http://listen.181fm.com/181-star90s_128k.mp3", "MP3", 128, -6.4f},

	{"eq_jazz", "Naim Jazz", "http://mscp3.live-streams.nl:8340/jazz-flac.flac", "FLAC", 0, -3.7f},
	{"eq_jazz", "Linn Jazz", "http://radio.linn.co.uk:8000/autodj", "MP3", 320, -4.8f},
	{"eq_jazz", "FIP Jazz", "http://icecast.radiofrance.fr/fipjazz-midfi.mp3",
	 "MP3", 128, -2.1f, RADIO_FRANCE(65)},
	{"eq_jazz", "TSF Jazz Paris", "http://tsfjazz.ice.infomaniak.ch/tsfjazz-high.mp3", "MP3", 128, -4.6f},
	{"eq_jazz", "WRTI 90.1 Jazz", "http://wrti-live.streamguys1.com/jazz-mp3", "MP3", 128, -4.1f},

	{"Fusion", "SomaFM Sonic Universe", "http://somafm.com/sonicuniverse256.pls", "MP3", 256, -3.2f},

	{"Blues", "1.FM Absolute Blues Hits", "http://strm112.1.fm/blues_mobile_mp3", "MP3", 256, -8.8f},
	{"Blues", "BluesWave Radio", "http://blueswave.radio:8002/blues320", "MP3", 320, -7.6f},

	{"Soul", "FIP Groove", "http://icecast.radiofrance.fr/fipgroove-midfi.mp3",
	 "MP3", 128, -2.1f, RADIO_FRANCE(66)},
	{"Soul", "SomaFM Seven Inch Soul", "http://somafm.com/7soul.pls", "MP3", 160, -6.6f},
	{"Soul", "Luxfunk Radio", "http://luxfunkbroadcast.com/proxy/luxfunkradio/stream", "MP3", 192, -7.9f},

	{"R&B", "181.FM Classic R&B", "http://listen.181fm.com/181-classicrnb_128k.mp3", "MP3", 128, -7.9f},
	{"R&B", "181.FM True R&B", "http://listen.181fm.com/181-rnb_128k.mp3", "MP3", 128, -6.3f},

	{"eq_classical", "Naim Classical", "http://mscp3.live-streams.nl:8250/class-flac.flac", "FLAC", 0, 2.6f},
	{"eq_classical", "Linn Classical", "http://radio.linn.co.uk:8004/autodj", "MP3", 320, 3.7f},
	{"eq_classical", "France Musique", "http://icecast.radiofrance.fr/francemusique-midfi.mp3",
	 "MP3", 128, -0.3f, RADIO_FRANCE(4)},
	{"eq_classical", "WCPE The Classical Station", "http://audio-mp3.ibiblio.org:8000/wcpe.mp3", "MP3", 128, -6.8f},
	{"eq_classical", "WRTI 90.1 Classical", "http://wrti-live.streamguys1.com/classical-mp3", "MP3", 128, -2.1f},

	{"stream_ambient", "SomaFM Groove Salad", "http://somafm.com/groovesalad256.pls", "MP3", 256, -1.9f},
	{"stream_ambient", "SomaFM Drone Zone", "http://somafm.com/dronezone256.pls", "MP3", 256, -4.2f},
	{"stream_ambient", "SomaFM Deep Space One", "http://somafm.com/deepspaceone.pls", "MP3", 128, -0.3f},

	{"stream_lo_fi", "CLIAMP Lofi", "https://radio.cliamp.stream/lofi/stream", "MP3", 128, -7.7f},

	{"Electronic", "SomaFM Beat Blender", "http://somafm.com/beatblender.pls", "MP3", 128, -0.4f},
	{"Electronic", "SomaFM cliqhop IDM", "http://somafm.com/cliqhop256.pls", "MP3", 256, -7.0f},
	{"Electronic", "Nightride FM Synthwave", "http://stream.nightride.fm/nightride.mp3", "MP3", 320, -5.4f},
	{"Electronic", "FIP Electro", "http://icecast.radiofrance.fr/fipelectro-midfi.mp3",
	 "MP3", 128, -1.0f, RADIO_FRANCE(74)},
	{"Electronic", "SomaFM The Trip", "http://somafm.com/thetrip.pls", "MP3", 128, -8.5f},

	{"eq_dance", "181.FM Energy 98", "http://listen.181fm.com/181-energy98_128k.mp3", "MP3", 128, -8.9f},

	{"Reggae", "SomaFM Heavyweight Reggae", "http://somafm.com/reggae256.pls", "MP3", 320, -2.6f},
	{"Reggae", "FIP Reggae", "http://icecast.radiofrance.fr/fipreggae-midfi.mp3",
	 "MP3", 128, -1.0f, RADIO_FRANCE(71)},

	{"Folk", "SomaFM Folk Forward", "http://somafm.com/folkfwd.pls", "MP3", 128, -7.0f},
	{"Folk", "SomaFM Boot Liquor", "http://somafm.com/bootliquor320.pls", "MP3", 320, -1.8f},
	{"Folk", "SomaFM ThistleRadio", "http://somafm.com/thistle.pls", "MP3", 128, -1.5f},

	{"Country", "181.FM Kickin' Country", "http://listen.181fm.com/181-kickincountry_128k.mp3", "MP3", 128, -8.0f},
	{"Country", "181.FM Real Country", "http://listen.181fm.com/181-realcountry_128k.mp3", "MP3", 128, -5.3f},

	{"Hip-Hop", "FIP Hip-Hop", "http://icecast.radiofrance.fr/fiphiphop-midfi.mp3",
	 "MP3", 128, -0.7f, RADIO_FRANCE(95)},
	{"Hip-Hop", "181.FM The Beat", "http://listen.181fm.com/181-beat_128k.mp3", "MP3", 128, -7.7f},

	{"eq_pop", "FIP Pop", "http://icecast.radiofrance.fr/fippop-midfi.mp3",
	 "MP3", 128, -2.0f, RADIO_FRANCE(78)},
	{"eq_pop", "181.FM Power 181", "http://listen.181fm.com/181-power_128k.mp3", "MP3", 128, -6.5f},

	{"Latin", "Latina Salsa", "http://latinasalsa.ice.infomaniak.ch/latinasalsa.mp3", "MP3", 128, -10.5f},

	{"World", "FIP Monde", "http://icecast.radiofrance.fr/fipworld-midfi.mp3",
	 "MP3", 128, -0.8f, RADIO_FRANCE(69)},
	{"World", "SomaFM Suburbs of Goa", "http://somafm.com/suburbsofgoa.pls", "MP3", 128, -5.0f},

	{"Lounge", "SomaFM Illinois Street Lounge", "http://somafm.com/illstreet.pls", "MP3", 128, -2.3f},
};
#define STATION_COUNT ((int)(sizeof(STATIONS) / sizeof(STATIONS[0])))
#define GENRES_MAX 40
#define GENRE_STATIONS_MAX 12

// What both pages show while there is no network.
typedef struct {
	lv_obj_t *notice, *wifi_row;
} offline_t;

lv_obj_t *streamgenre_screen;
static struct {
	int first, count; // in STATIONS
	lv_obj_t *row;
} genres[GENRES_MAX];
static int genre_count, open_genre;
static lv_obj_t *genre_page, *genre_title, *genre_list;
static lv_obj_t *station_rows[GENRE_STATIONS_MAX]; // of the open genre
static offline_t offline[2];

static bool wifi_is_connected(void) {
	wifi_status_t status;
	wifi_get_status(&status);
	return status.state == WIFI_STATE_CONNECTED && status.ip[0] != '\0';
}

static bool station_is_loaded(int index) {
	radio_station_t now;
	return radio_current_station(&now) && strcmp(now.url, STATIONS[index].url) == 0;
}

static void refresh_offline(offline_t *o, bool connected) {
	lv_obj_set_hidden(o->notice, connected);
	lv_obj_set_hidden(o->wifi_row, connected);
}

// The lists while there is a network, the way to the Wi-Fi settings while there is
// not; and the mark on the station that is on, and on its genre.
static void refresh(void) {
	bool connected = wifi_is_connected(), playing = radio_is_playing();
	refresh_offline(&offline[0], connected);
	refresh_offline(&offline[1], connected);
	static bool was_connected;
	if (connected != was_connected) { // another list altogether: from its top
		was_connected = connected;
		lv_obj_scroll_to_y(genre_page, 0, LV_ANIM_OFF);
		lv_obj_scroll_to_y(genre_list, 0, LV_ANIM_OFF);
	}
	for (int g = 0; g < genre_count; g++) {
		bool on = false;
		for (int i = 0; i < genres[g].count; i++) {
			bool this_one = playing && station_is_loaded(genres[g].first + i);
			on = on || this_one;
			if (g == open_genre) {
				settingsrow_chevron_active(station_rows[i], this_one);
			}
		}
		settingsrow_chevron_active(genres[g].row, on);
		lv_obj_set_hidden(genres[g].row, !connected);
	}
	for (int i = 0; i < GENRE_STATIONS_MAX; i++) {
		lv_obj_set_hidden(station_rows[i], !connected || i >= genres[open_genre].count);
	}
}

static void poll_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == stream_screen || lv_screen_active() == streamgenre_screen) {
		refresh();
	}
}

static void write_names(void) {
	for (int g = 0; g < genre_count; g++) {
		lv_label_set_text(settingsrow_name_label(genres[g].row), tr(STATIONS[genres[g].first].genre));
	}
	lv_label_set_text(genre_title, tr(STATIONS[genres[open_genre].first].genre));
	settingsrow_title_realign(genre_title);
	for (int i = 0; i < genres[open_genre].count; i++) {
		lv_label_set_text(settingsrow_name_label(station_rows[i]), STATIONS[genres[open_genre].first + i].name);
	}
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	// A change of language goes by the words on the screen, and takes the genre
	// Country for a nation.
	write_names();
	refresh();
}

static void show_genre(int g) {
	open_genre = g;
	write_names();
	lv_obj_scroll_to_y(genre_list, 0, LV_ANIM_OFF);
	refresh();
}

static void genre_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	show_genre((int)(intptr_t)lv_event_get_user_data(e));
	switch_screen(streamgenre_screen);
}

static void station_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return;
	}
	int index = genres[open_genre].first + (int)(intptr_t)lv_event_get_user_data(e);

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
		snprintf(station.titles_url, sizeof(station.titles_url), "%s", STATIONS[index].titles ? STATIONS[index].titles : "");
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

static lv_obj_t *build_page(lv_obj_t *screen, gui_config_t *cfg, const char *title, offline_t *o) {
	lv_obj_t *page = settingsrow_page(screen, cfg, title);
	player_sheet_attach_drag(page, true);
	o->notice = lv_label_create(page);
	lv_label_set_text(o->notice, tr("enable_wi_fi_first"));
	lv_label_set_long_mode(o->notice, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(o->notice, lv_pct(100));
	lv_obj_add_style(o->notice, &theme_style_text, 0);
	lv_obj_set_style_text_font(o->notice, &font_ui_22, 0);
	lv_obj_set_style_text_align(o->notice, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_pad_ver(o->notice, 8, 0);
	o->wifi_row = settingsrow_add(page, "wi_fi_settings", NULL, wifi_row_cb, NULL);
	lv_obj_add_event_cb(screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	return page;
}

void streampage_init(gui_config_t *cfg) {
	genre_page = build_page(stream_screen, cfg, "stream", &offline[0]);
	for (int i = 0; i < STATION_COUNT; i++) {
		if (i == 0 || strcmp(STATIONS[i].genre, STATIONS[i - 1].genre) != 0) {
			if (genre_count == GENRES_MAX) {
				break;
			}
			genres[genre_count].first = i;
			genres[genre_count].row = settingsrow_add(genre_page, STATIONS[i].genre, NULL, genre_cb, (void *)(intptr_t)genre_count);
			settingsrow_add_accent_icon(genres[genre_count].row, &icon_radio_player);
			genre_count++;
		}
		if (genres[genre_count - 1].count < GENRE_STATIONS_MAX) {
			genres[genre_count - 1].count++;
		}
	}

	// Built with the longest of the headings it will have, which sets their size.
	genre_list = build_page(streamgenre_screen, cfg, "Progressive", &offline[1]);
	genre_title = settingsrow_page_title(streamgenre_screen);
	settingsrow_title_corner_slots(genre_title, cfg, 0);
	for (int i = 0; i < GENRE_STATIONS_MAX; i++) {
		station_rows[i] = settingsrow_add(genre_list, "", NULL, station_cb, (void *)(intptr_t)i);
		// No icon and a size smaller than the genres: the names need the room.
		settingsrow_name_lines(station_rows[i], 2);
		lv_obj_set_style_text_font(settingsrow_name_label(station_rows[i]), &font_ui_20, 0);
	}
	show_genre(0);

	// The Wi-Fi and the station both change while a page is open.
	lv_timer_create(poll_cb, 1000, NULL);
}
