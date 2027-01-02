#include "ipodmenus.h"

#include <stdio.h>
#include <stdlib.h>

#include "src/gui/audio/dacpage.h"
#include "src/gui/audio/peqpage.h"
#include "src/gui/calculator/calculator.h"
#include "src/gui/ebook/ebookpage.h"
#include "src/gui/extras/calendars.h"
#include "src/gui/extras/clocks.h"
#include "src/gui/extras/contacts.h"
#include "src/gui/extras/screenlock.h"
#include "src/gui/extras/stopwatch.h"
#include "src/gui/flappybird/flappybird.h"
#include "src/gui/games/dino.h"
#include "src/gui/games/game2048.h"
#include "src/gui/games/snake.h"
#include "src/gui/gearboy/gearboypage.h"
#include "src/gui/library/audiobooks.h"
#include "src/gui/library/browser.h"
#include "src/gui/library/cardmedia.h"
#include "src/gui/library/libraryscan.h"
#include "src/gui/library/medialist.h"
#include "src/gui/library/music.h"
#include "src/gui/library/playlistpage.h"
#include "src/gui/library/search.h"
#include "src/gui/library/stats.h"
#include "src/gui/library/textview.h"
#include "src/gui/notes/notes.h"
#include "src/gui/nowplaying/coverflow.h"
#include "src/gui/pet/petpage.h"
#include "src/gui/settings/appearance.h"
#include "src/gui/settings/devoptions.h"
#include "src/gui/settings/language.h"
#include "src/gui/settings/musicsettings.h"
#include "src/gui/settings/plugins.h"
#include "src/gui/settings/powersettings.h"
#include "src/gui/settings/settings.h"
#include "src/gui/settings/systempage.h"
#include "src/gui/settings/timeset.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/gui/shell/morepage.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/topbar.h"
#include "src/gui/tagmanager/tagmanager.h"
#include "src/gui/tapedeck/tapedeck.h"
#include "src/gui/time/timepage.h"
#include "src/gui/vault/vaultpage.h"
#include "src/gui/weather/weatherpage.h"
#include "src/gui/wireless/wireless.h"
#include "src/system/addons/addons.h"
#include "src/system/audio/alsa-controls.h"
#include "src/system/audio/replaygain.h"
#include "src/system/bluetooth/bluetooth.h"
#include "src/system/core/lang.h"
#include "src/system/library/library.h"
#include "src/system/playback/device_state.h"
#include "src/system/playback/playlist.h"

#define ITEMS(a) a, (int)(sizeof(a) / sizeof((a)[0]))
#define LEGAL_FILE "/usr/resource/sonix/legal/legal.txt"
#define LEGAL_MAX (100 * 1024)

static lv_obj_t *videos_screen, *videosettings_screen, *games_screen, *playback_menu_screen, *general_screen;
static ipodmenu_t *playback_menu;

// A page whose module is switched off was never built.
static bool module_on(const char *id) {
	if (addons_enabled(id)) {
		return true;
	}
	gui_notify_popup_long("module_off");
	return false;
}

// ---------------------------------------------------------------------------
// Music
// ---------------------------------------------------------------------------

static void open_list(const char *title, library_list_t kind, library_filter_t filter) {
	medialist_open(tr(title), kind, filter, NULL);
}

static void open_coverflow(void) { coverflow_show(); }

static void open_artists(void) { open_list("artists", LIBRARY_LIST_ARTISTS, LIBRARY_FILTER_NONE); }
static void open_albums(void) { open_list("albums", LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_NONE); }
static void open_compilations(void) { open_list("compilations", LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_COMPILATION); }
static void open_songs(void) { open_list("songs", LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE); }
static void open_genres(void) { open_list("music_genres", LIBRARY_LIST_GENRES, LIBRARY_FILTER_NONE); }
static void open_composers(void) { open_list("composers", LIBRARY_LIST_COMPOSERS, LIBRARY_FILTER_NONE); }
static void open_favourites(void) { open_list("favourites", LIBRARY_LIST_FAVOURITES, LIBRARY_FILTER_NONE); }
static void open_album_artists(void) {
	open_list("music_album_artists", LIBRARY_LIST_ALBUM_ARTISTS, LIBRARY_FILTER_NONE);
}

static const ipodmenu_item_t MUSIC[] = {
	{.label = "cover_flow", .action = open_coverflow},
	{.label = "playlists", .action = playlistpage_open},
	{.label = "artists", .action = open_artists},
	{.label = "albums", .action = open_albums},
	{.label = "compilations", .action = open_compilations},
	{.label = "songs", .action = open_songs},
	{.label = "music_genres", .action = open_genres},
	{.label = "composers", .action = open_composers},
	{.label = "audiobooks", .action = audiobooks_open},
	{.label = "search_2", .action = search_open},
	// This player's own.
	{.label = "favourites", .action = open_favourites},
	{.label = "music_most_played", .action = medialist_open_most_played},
	{.label = "music_years", .action = medialist_open_years},
	{.label = "music_album_artists", .action = open_album_artists},
	{.label = "music_folders", .page = &browser_screen},
	{.label = "stats", .page = &stats_screen},
	{.label = "music_scan_library", .action = libraryscan_choose_folders},
};

// ---------------------------------------------------------------------------
// Videos
// ---------------------------------------------------------------------------

static void open_movies(void) { cardmedia_open(CARDMEDIA_MOVIES); }
static void open_rentals(void) { cardmedia_open(CARDMEDIA_RENTALS); }
static void open_tv_shows(void) { cardmedia_open(CARDMEDIA_TV_SHOWS); }
static void open_music_videos(void) { cardmedia_open(CARDMEDIA_MUSIC_VIDEOS); }
static void open_video_playlists(void) { cardmedia_open(CARDMEDIA_VIDEO_PLAYLISTS); }

static const ipodmenu_item_t VIDEOS[] = {
	{.label = "movies", .action = open_movies},
	{.label = "rentals", .action = open_rentals},
	{.label = "tv_shows", .action = open_tv_shows},
	{.label = "music_videos", .action = open_music_videos},
	{.label = "video_playlists", .action = open_video_playlists},
	{.label = "settings", .page = &videosettings_screen},
};

static bool has_eq(void) { return addons_enabled("eq"); }
static bool has_volume_limit(void) { return addons_enabled("volume_limit"); }

static const ipodmenu_item_t VIDEO_SETTINGS[] = {
	{.label = "settings_screen", .page_of = settings_screen_page},
	{.label = "equaliser", .page_of = musicsettings_eq_screen, .shown = has_eq},
	{.label = "musicsettings_volume_limit", .page_of = musicsettings_volume_limit_screen, .shown = has_volume_limit},
};

// ---------------------------------------------------------------------------
// Extras
// ---------------------------------------------------------------------------

static void open_notes(void) {
	if (module_on("notes")) {
		notes_open();
	}
}

static bool has_books(void) { return addons_enabled("ebook"); }
static bool has_calculator(void) { return addons_enabled("calculator"); }
static bool has_tagmanager(void) { return addons_enabled("tagmanager"); }
static bool has_tapedeck(void) { return addons_enabled("tapedeck"); }
static bool has_vault(void) { return addons_enabled("vault"); }

static const ipodmenu_item_t EXTRAS[] = {
	{.label = "alarms", .page = &alarms_screen},
	{.label = "calendars", .action = calendars_open},
	{.label = "clocks", .page = &clocks_screen},
	{.label = "contacts", .action = contacts_open},
	{.label = "games", .page = &games_screen},
	{.label = "notes", .action = open_notes},
	{.label = "screen_lock", .action = screenlock_open},
	{.label = "stopwatch", .page = &stopwatch_screen},
	// This player's own.
	{.label = "timer", .page = &timer_screen},
	{.label = "weather", .page = &weather_screen},
	{.label = "dac", .page = &dacpage_screen},
	{.label = "books", .action = ebookpage_open, .shown = has_books},
	{.label = "calculator", .action = calculator_open, .shown = has_calculator},
	{.label = "Tag Manager", .action = tagmanager_open, .shown = has_tagmanager},
	{.label = "tape_deck", .action = tapedeck_open, .shown = has_tapedeck},
	{.label = "vault", .action = vault_open, .shown = has_vault},
};

static bool has_flappy(void) { return addons_enabled("flappy"); }
static bool has_2048(void) { return addons_enabled("game2048"); }
static bool has_snake(void) { return addons_enabled("snake"); }
static bool has_dino(void) { return addons_enabled("dino"); }
static bool has_pet(void) { return addons_enabled("pet"); }
#if GB_CORE
static bool has_gearboy(void) { return addons_enabled("gearboy"); }
#endif
static bool has_no_game(void) {
	return !has_flappy() && !has_2048() && !has_snake() && !has_dino() && !has_pet()
#if GB_CORE
		   && !has_gearboy()
#endif
		;
}

static const ipodmenu_item_t GAMES[] = {
	{.label = "flappy_bird", .action = flappybird_open, .shown = has_flappy},
	{.label = "2048", .action = game2048_open, .shown = has_2048},
	{.label = "snake", .action = snake_open, .shown = has_snake},
	{.label = "dino", .action = dino_open, .shown = has_dino},
	{.label = "pet", .action = petpage_open, .shown = has_pet},
#if GB_CORE
	{.label = "gearboy", .page = &gearboypage_screen, .shown = has_gearboy},
#endif
	{.label = "games_switch_on", .page = &plugins_screen, .shown = has_no_game},
};

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

static const char *on_off(bool on) { return tr(on ? "on" : "off"); }

// The player keeps the two as one mode, in which a repeated song is never
// shuffled as well.
static const char *shuffle_value(void) {
	playback_mode_t mode = playlist_get_mode();
	return tr(mode == PLAYBACK_MODE_SHUFFLE || mode == PLAYBACK_MODE_SHUFFLE_REPEAT ? "songs" : "off");
}

static const char *repeat_value(void) {
	switch (playlist_get_mode()) {
	case PLAYBACK_MODE_REPEAT_ALL:
	case PLAYBACK_MODE_SHUFFLE_REPEAT:
		return tr("repeat_all");
	case PLAYBACK_MODE_REPEAT_ONE:
		return tr("repeat_one");
	default:
		return tr("off");
	}
}

static void next_shuffle(void) {
	switch (playlist_get_mode()) {
	case PLAYBACK_MODE_SHUFFLE: playlist_set_mode(PLAYBACK_MODE_NORMAL); break;
	case PLAYBACK_MODE_SHUFFLE_REPEAT: playlist_set_mode(PLAYBACK_MODE_REPEAT_ALL); break;
	case PLAYBACK_MODE_REPEAT_ALL: playlist_set_mode(PLAYBACK_MODE_SHUFFLE_REPEAT); break;
	default: playlist_set_mode(PLAYBACK_MODE_SHUFFLE); break;
	}
}

static void next_repeat(void) {
	switch (playlist_get_mode()) {
	case PLAYBACK_MODE_NORMAL: playlist_set_mode(PLAYBACK_MODE_REPEAT_ALL); break;
	case PLAYBACK_MODE_SHUFFLE: playlist_set_mode(PLAYBACK_MODE_SHUFFLE_REPEAT); break;
	case PLAYBACK_MODE_REPEAT_ALL:
	case PLAYBACK_MODE_SHUFFLE_REPEAT: playlist_set_mode(PLAYBACK_MODE_REPEAT_ONE); break;
	default: playlist_set_mode(PLAYBACK_MODE_NORMAL); break;
	}
}

static void open_legal(void) {
	char *text = malloc(LEGAL_MAX + 1);
	FILE *f = text ? fopen(LEGAL_FILE, "rb") : NULL;
	size_t size = f ? fread(text, 1, LEGAL_MAX, f) : 0;
	if (f) {
		fclose(f);
	}
	if (size > 0) {
		text[size] = '\0';
		textview_open_text(tr("legal"), text, NULL, false);
	} else {
		gui_notify_popup("files_text_unreadable");
	}
	free(text);
}

static const ipodmenu_item_t SETTINGS[] = {
	{.label = "system_about", .page = &sysinfo_screen},
	{.label = "shuffle", .action = next_shuffle, .value = shuffle_value},
	{.label = "repeat", .action = next_repeat, .value = repeat_value},
	{.label = "playback", .page = &playback_menu_screen},
	{.label = "general", .page = &general_screen},
	{.label = "settings_date_time", .action = timeset_show},
	{.label = "language", .page = &language_screen},
	{.label = "legal", .action = open_legal},
	{.label = "reset_settings", .action = systempage_factory_reset, .at_once = true},
};

static const char *replaygain_value(void) {
	static const char *const TAGS[] = {"off", "track", "replaygain_album", "track_when_shuffled"};
	return tr(TAGS[replaygain_mode() & 3]);
}

static const char *soundcheck_value(void) {
	static const char *const TAGS[] = {"off", "soundcheck_adaptive", "soundcheck_consistent", "off"};
	return tr(TAGS[soundcheck_mode() & 3]);
}

static const char *gapless_value(void) { return on_off(musicsettings_gapless_enabled()); }
static void next_gapless(void) { musicsettings_set_gapless_enabled(!musicsettings_gapless_enabled()); }
static const char *gain_value(void) { return on_off(musicsettings_high_gain()); }
static void next_gain(void) { musicsettings_set_high_gain(!musicsettings_high_gain()); }

// Full level out of the 3.5 mm socket for an amplifier, so it is asked first.
static const char *lineout_value(void) { return on_off(lineout_is_active()); }
static void lineout_put(bool on) {
	lineout_set(on);
	topbar_refresh_volume(get_volume_percent());
	ipodmenu_refresh(playback_menu);
}
static void lineout_confirmed(void *unused) {
	(void)unused;
	lineout_put(true);
}
static void next_lineout(void) {
	if (lineout_is_active()) {
		lineout_put(false);
	} else if (bluetooth_audio_active()) {
		gui_notify_popup("line_out_needs_the_jack");
	} else {
		confirm_show("line_out", tr("line_out_warning"), "line_out_activate", lineout_confirmed, NULL);
	}
}

static bool has_peq(void) { return addons_enabled("peq"); }
static bool has_mseb(void) { return addons_enabled("mseb"); }
static bool has_soundfield(void) { return addons_enabled("soundfield"); }
static bool has_crossfeed(void) { return addons_enabled("crossfeed"); }
static bool has_balance(void) { return addons_enabled("channel_balance"); }

static const ipodmenu_item_t PLAYBACK[] = {
	{.label = "musicsettings_replay_gain", .action = musicsettings_next_replaygain, .value = replaygain_value},
	{.label = "musicsettings_sound_check", .action = musicsettings_next_soundcheck, .value = soundcheck_value},
	{.label = "equaliser", .page_of = musicsettings_eq_screen, .shown = has_eq},
	{.label = "musicsettings_fade_crossfade", .page_of = musicsettings_fade_screen},
	{.label = "musicsettings_gapless_playback", .action = next_gapless, .value = gapless_value},
	{.label = "musicsettings_volume_limit", .page_of = musicsettings_volume_limit_screen, .shown = has_volume_limit},
	{.label = "peq", .page_of = peqpage_screen, .shown = has_peq},
	{.label = "mseb", .page_of = musicsettings_mseb_screen, .shown = has_mseb},
	{.label = "musicsettings_soundfield", .page_of = musicsettings_soundfield_screen, .shown = has_soundfield},
	{.label = "musicsettings_crossfeed", .page_of = musicsettings_crossfeed_screen, .shown = has_crossfeed},
	{.label = "musicsettings_channel_balance", .page_of = musicsettings_balance_screen, .shown = has_balance},
	{.label = "musicsettings_high_gain", .action = next_gain, .value = gain_value},
	{.label = "line_out", .action = next_lineout, .value = lineout_value},
	{.label = "musicsettings_filters", .page_of = musicsettings_filter_screen},
	{.label = "musicsettings_playback_options", .page_of = musicsettings_playback_screen},
	{.label = "music_settings_all", .page = &musicsettings_screen},
};

static const ipodmenu_item_t GENERAL[] = {
	{.label = "wireless", .page = &wireless_screen},
	{.label = "settings_screen", .page_of = settings_screen_page},
	{.label = "power", .page = &powersettings_screen},
	{.label = "music_scan_library", .action = libraryscan_choose_folders},
	{.label = "musicsettings_scan_options", .page_of = musicsettings_scan_screen},
	{.label = "musicsettings_display_options", .page_of = musicsettings_display_screen},
	{.label = "musicsettings_library", .page_of = musicsettings_library_screen},
	{.label = "appearance", .page = &appearance_screen},
	{.label = "more", .page_of = settings_other_page},
	{.label = "plugins", .page = &plugins_screen},
	{.label = "system", .page = &systempage_screen},
	{.label = "developer_options", .page = &devoptions_screen, .shown = systempage_devoptions_unlocked},
};

// ---------------------------------------------------------------------------

lv_obj_t *ipodmenus_videos(void) { return videos_screen; }

static lv_obj_t *menu_page(const char *title, const ipodmenu_item_t *items, int count) {
	lv_obj_t *screen = lv_obj_create(NULL);
	ipodmenu_add_items(ipodmenu_build(screen, title), items, count);
	return screen;
}

void ipodmenus_init(gui_config_t *cfg) {
	stopwatch_init();
	clocks_init(cfg);
	contacts_init(cfg);
	calendars_init(cfg);

	ipodmenu_add_items(ipodmenu_build(music_screen, "music"), ITEMS(MUSIC));
	ipodmenu_add_items(ipodmenu_build(morepage_screen, "extras"), ITEMS(EXTRAS));
	ipodmenu_add_items(ipodmenu_build(settings_screen, "settings"), ITEMS(SETTINGS));
	videos_screen = menu_page("videos", ITEMS(VIDEOS));
	videosettings_screen = menu_page("settings", ITEMS(VIDEO_SETTINGS));
	games_screen = menu_page("games", ITEMS(GAMES));
	playback_menu_screen = lv_obj_create(NULL);
	playback_menu = ipodmenu_build(playback_menu_screen, "playback");
	ipodmenu_add_items(playback_menu, ITEMS(PLAYBACK));
	general_screen = menu_page("general", ITEMS(GENERAL));
}
