#include "weatherpage.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "src/gui/board_profile.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/time/datetext.h"
#include "src/gui/weather/weather_icon.h"
#include "src/gui/wireless/wifisettings.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/device/clock.h"
#include "src/system/net/weather.h"
#include "src/system/net/wifi.h"

lv_obj_t *weather_screen;
lv_obj_t *weathercity_screen;

#define FRESH_MS (15 * 60 * 1000) // the service has new figures this often
#define RETRY_MS (30 * 1000)	  // after a failure, while the page stays open
#define CLOCK_RETRY_MS (5 * 60 * 1000) // and under the charging clock, which may be up all night
#define OLD_MS (60 * 60 * 1000)		   // the clock no longer calls it the weather now
#define CREDIT "Weather data by Open-Meteo.com" // a condition of using it

static weather_place_t place; // no name: none chosen yet
static weather_report_t report;
static bool have_report, fetching, failed;
static int64_t report_at, failed_at; // uptime_ms()

static lv_obj_t *notice, *choose_row, *wifi_row;
static lv_obj_t *now_card, *place_label, *now_icon, *now_label, *text_label;
static lv_obj_t *facts, *today_label, *feels_label, *humidity_label, *wind_label;
static lv_obj_t *days_card, *credit;
static struct {
	lv_obj_t *row, *name, *icon, *rain, *range;
} day_rows[WEATHER_DAYS - 1]; // from tomorrow: today has the hours
static lv_obj_t *hours_card, *strip;
static struct {
	lv_obj_t *cell, *time, *icon, *temperature, *rain;
} hour_cells[WEATHER_HOURS];

static lv_obj_t *field, *list, *list_notice;
static keyboard_t *keyboard;
static lv_obj_t *place_rows[WEATHER_PLACES];
static weather_place_t found[WEATHER_PLACES];
static unsigned search_serial; // answers to an older question are dropped
static int searching;
static int list_top, list_bottom, keyboard_height;

// Not LVGL's ticks: those stand still while the player sleeps, and the weather
// from before a night in standby would pass for new.
static int64_t uptime_ms(void) {
	struct timespec ts;
#ifdef CLOCK_BOOTTIME
	if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0)
#endif
		clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static bool online(void) {
	wifi_status_t status;
	wifi_get_status(&status);
	return status.state == WIFI_STATE_CONNECTED && status.ip[0] != '\0';
}

// ---------------------------------------------------------------------------
// The place, kept in the config
// ---------------------------------------------------------------------------

static void load_place(void) {
	memset(&place, 0, sizeof(place));
	snprintf(place.name, sizeof(place.name), "%s", config_get("weather", "place", ""));
	place.latitude = atof(config_get("weather", "latitude", "0"));
	place.longitude = atof(config_get("weather", "longitude", "0"));
}

static void save_place(void) {
	char text[32];
	config_set("weather", "place", place.name);
	snprintf(text, sizeof(text), "%.4f", place.latitude);
	config_set("weather", "latitude", text);
	snprintf(text, sizeof(text), "%.4f", place.longitude);
	config_set("weather", "longitude", text);
	config_save();
}

// ---------------------------------------------------------------------------
// The two questions, each asked on a thread of its own
// ---------------------------------------------------------------------------

typedef struct {
	void (*done)(void *);
	char query[128]; // a search, or empty for a report on `where`
	unsigned serial;
	weather_place_t where, places[WEATHER_PLACES];
	int count;
	bool ok;
	weather_report_t report;
} job_t;

static void *worker(void *user) {
	job_t *job = user;
	thread_be_background("weather");
	if (job->query[0]) {
		job->count = weather_search(job->query, job->places, WEATHER_PLACES);
	} else {
		job->ok = weather_fetch(&job->where, &job->report);
	}
	// The queue is full for a moment at most, and the page waits for this.
	while (!gui_post(job->done, job)) {
		usleep(50 * 1000);
	}
	return NULL;
}

static bool start(job_t *job) {
	pthread_t thread;
	if (pthread_create(&thread, NULL, worker, job) != 0) {
		free(job);
		return false;
	}
	pthread_detach(thread);
	return true;
}

// ---------------------------------------------------------------------------
// The weather
// ---------------------------------------------------------------------------

static const lv_image_dsc_t *picture(int code, bool daylight, bool small) {
	switch (weather_picture(code)) {
	case WEATHER_SUN:
		if (daylight) {
			return small ? &icon_weather_sun_small : &icon_weather_sun;
		}
		return small ? &icon_weather_moon_small : &icon_weather_moon;
	case WEATHER_PARTLY:
		if (daylight) {
			return small ? &icon_weather_partly_small : &icon_weather_partly;
		}
		return small ? &icon_weather_partly_night_small : &icon_weather_partly_night;
	case WEATHER_FOG: return small ? &icon_weather_fog_small : &icon_weather_fog;
	case WEATHER_RAIN: return small ? &icon_weather_rain_small : &icon_weather_rain;
	case WEATHER_SNOW: return small ? &icon_weather_snow_small : &icon_weather_snow;
	case WEATHER_STORM: return small ? &icon_weather_storm_small : &icon_weather_storm;
	default: return small ? &icon_weather_cloud_small : &icon_weather_cloud;
	}
}

static void show_hours(void) {
	static int first = -1;
	bool h24 = clock_use_24h();
	for (int i = 0; i < WEATHER_HOURS; i++) {
		const weather_hour_t *hour = &report.hours[i];
		lv_obj_set_hidden(hour_cells[i].cell, i >= report.hour_count);
		if (i >= report.hour_count) {
			continue;
		}
		if (h24) {
			lv_label_set_text_fmt(hour_cells[i].time, "%02d:00", hour->hour);
		} else {
			lv_label_set_text_fmt(hour_cells[i].time, "%d %s", hour->hour % 12 ? hour->hour % 12 : 12, hour->hour < 12 ? "AM" : "PM");
		}
		lv_image_set_src(hour_cells[i].icon, picture(hour->code, hour->daylight, true));
		lv_label_set_text_fmt(hour_cells[i].temperature, "%d°", hour->temperature);
		if (hour->rain > 0) {
			lv_label_set_text_fmt(hour_cells[i].rain, "%d%%", hour->rain);
		} else {
			lv_label_set_text(hour_cells[i].rain, "");
		}
	}
	// Left where the finger put it, until another hour comes first.
	if (report.hour_count && report.hours[0].hour != first) {
		first = report.hours[0].hour;
		lv_obj_scroll_to_x(strip, 0, LV_ANIM_OFF);
	}
}

static void show_report(void) {
	lv_label_set_text(place_label, place.name);
	lv_image_set_src(now_icon, picture(report.code, report.daylight, false));
	lv_label_set_text_fmt(now_label, "%d°C", report.temperature);
	lv_label_set_text(text_label, tr(weather_text(report.code)));
	lv_label_set_text_fmt(feels_label, tr("weather_feels"), report.feels);
	lv_label_set_text_fmt(humidity_label, tr("weather_humidity"), report.humidity);
	lv_label_set_text_fmt(wind_label, tr("weather_wind"), report.wind);
	lv_obj_set_hidden(today_label, !report.day_count);
	lv_label_set_text_fmt(today_label, "%d° / %d°", report.days[0].low, report.days[0].high);
	show_hours();
	for (int i = 0; i < WEATHER_DAYS - 1; i++) {
		const weather_day_t *day = &report.days[i + 1];
		lv_obj_set_hidden(day_rows[i].row, i + 1 >= report.day_count);
		if (i + 1 >= report.day_count) {
			continue;
		}
		lv_label_set_text_fmt(day_rows[i].name, "%s %d", tr(DATETEXT_DAYS[day->weekday]), day->day);
		lv_image_set_src(day_rows[i].icon, picture(day->code, true, true));
		if (day->rain > 0) {
			lv_label_set_text_fmt(day_rows[i].rain, "%d%%", day->rain);
		} else {
			lv_label_set_text(day_rows[i].rain, "");
		}
		lv_label_set_text_fmt(day_rows[i].range, "%d° / %d°", day->low, day->high);
	}
}

static void refresh(void) {
	bool connected = online(), chosen = place.name[0] != '\0';
	const char *text = "";
	if (!connected) {
		text = "enable_wi_fi_first";
	} else if (chosen && !have_report) {
		text = failed ? "weather_failed" : "loading";
	}
	lv_label_set_text(notice, text[0] ? tr(text) : "");
	lv_obj_set_hidden(notice, !text[0]);
	lv_obj_set_hidden(wifi_row, connected);
	lv_obj_set_hidden(choose_row, !connected || chosen);
	lv_obj_set_hidden(now_card, !have_report);
	lv_obj_set_hidden(hours_card, !have_report || !report.hour_count);
	lv_obj_set_hidden(days_card, !have_report || report.day_count < 2);
	lv_obj_set_hidden(credit, !have_report);
}

static void fetch_if_due(int retry_ms);

static void report_done(void *user) {
	job_t *job = user;
	fetching = false;
	// Another place may have been chosen meanwhile.
	if (job->where.latitude == place.latitude && job->where.longitude == place.longitude) {
		failed = !job->ok;
		if (job->ok) {
			report = job->report;
			have_report = true;
			report_at = uptime_ms();
			show_report();
		} else {
			failed_at = uptime_ms();
		}
	}
	free(job);
	if (lv_screen_active() == weather_screen) {
		fetch_if_due(RETRY_MS);
		refresh();
	}
}

static void fetch_if_due(int retry_ms) {
	if (fetching || !place.name[0] || (have_report && uptime_ms() - report_at < FRESH_MS) ||
		(failed && uptime_ms() - failed_at < retry_ms) || !online()) {
		return;
	}
	job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	job->done = report_done;
	job->where = place;
	fetching = start(job);
}

bool weatherpage_current(int *temperature, const lv_image_dsc_t **icon, bool large) {
	fetch_if_due(CLOCK_RETRY_MS);
	if (!have_report || uptime_ms() - report_at >= OLD_MS) {
		return false;
	}
	*temperature = report.temperature;
	*icon = picture(report.code, report.daylight, !large);
	return true;
}

static void poll_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == weather_screen) {
		fetch_if_due(RETRY_MS);
		refresh();
	}
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	failed = false; // coming back asks again at once
	lv_obj_scroll_to_x(strip, 0, LV_ANIM_OFF);
	if (have_report) {
		show_report(); // the language may be another one now
	}
	fetch_if_due(RETRY_MS);
	refresh();
}

static void open_wifi_cb(lv_event_t *e) {
	(void)e;
	switch_screen(wifisettings_screen);
}

static void open_city_cb(lv_event_t *e) {
	(void)e;
	if (!player_sheet_drag_active() && !switcher_back_drag_active()) {
		switch_screen(weathercity_screen);
	}
}

// ---------------------------------------------------------------------------
// Choosing the place
// ---------------------------------------------------------------------------

static void keyboard_show(bool visible) {
	keyboard_set_visible(keyboard, visible);
	lv_obj_set_height(list, list_bottom - list_top - (visible ? keyboard_height : 0));
}

static void show_places(int count, const char *text) {
	for (int i = 0; i < WEATHER_PLACES; i++) {
		lv_obj_set_hidden(place_rows[i], i >= count);
		if (i < count) {
			lv_label_set_text_fmt(settingsrow_name_label(place_rows[i]), "%s%s%s", found[i].name, found[i].region[0] ? ", " : "",
								  found[i].region);
		}
	}
	lv_label_set_text(list_notice, text ? tr(text) : "");
	lv_obj_set_hidden(list_notice, !text);
	lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
}

static void search_done(void *user) {
	job_t *job = user;
	searching--;
	if (job->serial == search_serial && lv_screen_active() == weathercity_screen) {
		memcpy(found, job->places, sizeof(found));
		show_places(LV_MAX(job->count, 0), job->count < 0 ? "weather_failed" : job->count == 0 ? "no_results" : NULL);
	}
	free(job);
}

static void search_cb(lv_event_t *e) {
	(void)e;
	const char *text = lv_textarea_get_text(field);
	text += strspn(text, " ");
	if (!text[0] || searching >= 3) {
		return;
	}
	keyboard_show(false);
	if (!online()) {
		show_places(0, "enable_wi_fi_first");
		return;
	}
	job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	job->done = search_done;
	job->serial = ++search_serial;
	snprintf(job->query, sizeof(job->query), "%s", text);
	for (size_t n = strlen(job->query); n > 0 && job->query[n - 1] == ' '; n--) {
		job->query[n - 1] = '\0';
	}
	if (start(job)) {
		searching++;
		show_places(0, "loading");
	} else {
		show_places(0, "weather_failed");
	}
}

static void field_cb(lv_event_t *e) {
	(void)e;
	keyboard_show(true);
}

static void place_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	place = found[(intptr_t)lv_event_get_user_data(e)];
	save_place();
	load_place(); // rounded as it will be read back
	have_report = failed = false;
	switch_screen_return_to(weather_screen);
}

static void city_loaded_cb(lv_event_t *e) {
	(void)e;
	search_serial++;
	lv_textarea_set_text(field, "");
	keyboard_reset(keyboard);
	keyboard_show(true);
	lv_obj_add_state(field, LV_STATE_FOCUSED);
	show_places(0, NULL);
}

static void build_city_page(gui_config_t *cfg) {
	lv_obj_add_style(weathercity_screen, &theme_style_screen, 0);
	settingsrow_title_corner_slots(settingsrow_title(weathercity_screen, cfg, "weather_choose_place"), cfg, 0);
	int top = settingsrow_content_top(cfg), field_h = bp_pick(44, 62);

	field = lv_textarea_create(weathercity_screen);
	lv_textarea_set_one_line(field, true);
	lv_textarea_set_max_length(field, 60);
	lv_textarea_set_placeholder_text(field, "");
	lv_obj_set_size(field, cfg->screen_width - 2 * cfg->padding, field_h);
	lv_obj_set_scrollbar_mode(field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_align(field, LV_ALIGN_TOP_LEFT, cfg->padding, top);
	lv_obj_add_style(field, &theme_style_card, 0);
	lv_obj_set_style_radius(field, 12, 0);
	lv_obj_set_style_border_width(field, 0, 0);
	lv_obj_set_style_shadow_width(field, 0, 0);
	lv_obj_set_style_pad_hor(field, 10, 0);
	lv_obj_set_style_pad_ver(field, (field_h - lv_font_get_line_height(&font_ui_20)) / 2, 0);
	lv_obj_set_style_text_font(field, &font_ui_20, 0);
	lv_obj_add_event_cb(field, field_cb, LV_EVENT_CLICKED, NULL);
	keyboard_style_caret(field);

	list_top = top + field_h + bp_pick(6, 10);
	list_bottom = cfg->screen_height;
	keyboard_height = cfg->screen_width < 320 ? 144 : 316;
	list = lv_obj_create(weathercity_screen);
	lv_obj_remove_style_all(list);
	lv_obj_set_width(list, cfg->screen_width);
	lv_obj_set_pos(list, 0, list_top);
	lv_obj_set_style_pad_hor(list, cfg->padding, 0);
	lv_obj_set_style_pad_bottom(list, cfg->padding, 0);
	lv_obj_set_style_pad_row(list, bp_pick(4, 10), 0);
	lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scroll_dir(list, LV_DIR_VER);
	list_notice = lv_label_create(list);
	lv_label_set_long_mode(list_notice, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(list_notice, lv_pct(100));
	lv_obj_add_style(list_notice, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(list_notice, &font_ui_22, 0);
	lv_obj_set_style_pad_all(list_notice, 8, 0);
	for (int i = 0; i < WEATHER_PLACES; i++) {
		place_rows[i] = settingsrow_add(list, "", NULL, place_cb, (void *)(intptr_t)i);
		settingsrow_name_lines(place_rows[i], 2);
	}

	keyboard = keyboard_create(weathercity_screen, cfg->screen_width, keyboard_height, field, &icon_search, NULL, search_cb, NULL);
	keyboard_show(true);
	show_places(0, NULL);
	switcher_attach_back_gesture(weathercity_screen);
	switcher_attach_back_gesture(list);
	lv_obj_add_event_cb(weathercity_screen, city_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
}

// ---------------------------------------------------------------------------
// Building
// ---------------------------------------------------------------------------

static lv_obj_t *box(lv_obj_t *parent) {
	lv_obj_t *obj = lv_obj_create(parent);
	lv_obj_remove_style_all(obj);
	lv_obj_set_size(obj, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_scrollable(obj, false);
	lv_obj_set_event_bubble(obj, true);
	return obj;
}

static lv_obj_t *card(lv_obj_t *parent) {
	lv_obj_t *obj = lv_obj_create(parent);
	lv_obj_set_size(obj, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_add_style(obj, &theme_style_card, 0);
	lv_obj_set_style_radius(obj, bp_pick(bp_tile_radius(), 12), 0);
	lv_obj_set_style_border_width(obj, 0, 0);
	lv_obj_set_style_shadow_width(obj, 0, 0);
	lv_obj_set_style_pad_all(obj, bp_pick(8, 20), 0);
	lv_obj_set_style_pad_row(obj, bp_pick(4, 12), 0);
	lv_obj_set_scrollable(obj, false);
	lv_obj_set_event_bubble(obj, true);
	lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN);
	return obj;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, bool dim) {
	lv_obj_t *obj = lv_label_create(parent);
	lv_label_set_text(obj, "");
	lv_obj_add_style(obj, dim ? &theme_style_text_dim : &theme_style_text, 0);
	lv_obj_set_style_text_font(obj, font, 0);
	return obj;
}

static void refresh_theme(void) {
	lv_obj_set_style_image_recolor(now_icon, theme()->accent, 0);
	for (int i = 0; i < WEATHER_DAYS - 1; i++) {
		lv_obj_set_style_image_recolor(day_rows[i].icon, theme()->accent, 0);
	}
	for (int i = 0; i < WEATHER_HOURS; i++) {
		lv_obj_set_style_image_recolor(hour_cells[i].icon, theme()->accent, 0);
	}
}

// The next 24 hours side by side, drawn along with a finger. A press on it is not
// passed on: to the page the same movement means going back.
static void build_hours(lv_obj_t *page) {
	hours_card = card(page);
	lv_obj_set_style_pad_hor(hours_card, bp_pick(4, 12), 0);
	strip = lv_obj_create(hours_card);
	lv_obj_remove_style_all(strip);
	lv_obj_set_size(strip, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(strip, LV_FLEX_FLOW_ROW);
	lv_obj_set_scroll_dir(strip, LV_DIR_HOR);
	lv_obj_set_scroll_chain_ver(strip, true);
	lv_obj_set_scroll_chain_hor(strip, false);
	lv_obj_set_scroll_elastic(strip, false);
	lv_obj_set_scrollbar_mode(strip, LV_SCROLLBAR_MODE_OFF);
	for (int i = 0; i < WEATHER_HOURS; i++) {
		lv_obj_t *cell = hour_cells[i].cell = lv_obj_create(strip);
		lv_obj_remove_style_all(cell);
		// Four and a half to the width: the half says that there is more.
		lv_obj_set_size(cell, bp_pick(48, 88), LV_SIZE_CONTENT);
		lv_obj_set_scrollable(cell, false);
		lv_obj_set_clickable(cell, false);
		lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
		lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
		lv_obj_set_style_pad_row(cell, bp_pick(3, 8), 0);
		hour_cells[i].time = label(cell, &font_ui_18, true);
		hour_cells[i].icon = lv_image_create(cell);
		lv_obj_set_style_image_recolor_opa(hour_cells[i].icon, LV_OPA_COVER, 0);
		hour_cells[i].temperature = label(cell, &font_ui_22, false);
		hour_cells[i].rain = label(cell, &font_ui_18, true);
	}
}

void weatherpage_init(gui_config_t *cfg) {
	load_place();

	lv_obj_t *page = settingsrow_page(weather_screen, cfg, "weather");
	player_sheet_attach_drag(page, true);

	lv_obj_t *search = lv_btn_create(weather_screen);
	settingsrow_place_corner_button(search, cfg, 0);
	lv_obj_set_style_bg_opa(search, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(search, 0, 0);
	lv_obj_set_style_shadow_width(search, 0, 0);
	lv_obj_set_style_pad_all(search, 0, 0);
	lv_obj_add_event_cb(search, open_city_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *glass = lv_image_create(search);
	lv_image_set_src(glass, &icon_search);
	lv_obj_add_style(glass, &theme_style_icon, 0);
	settingsrow_scale_corner_icon(glass, cfg);
	lv_obj_center(glass);

	notice = label(page, &font_ui_22, false);
	lv_label_set_long_mode(notice, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(notice, lv_pct(100));
	lv_obj_set_style_text_align(notice, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_pad_ver(notice, 8, 0);
	wifi_row = settingsrow_add(page, "wi_fi_settings", NULL, open_wifi_cb, NULL);
	choose_row = settingsrow_add(page, "weather_choose_place", NULL, open_city_cb, NULL);

	now_card = card(page);
	place_label = label(now_card, &font_ui_22, true);
	lv_label_set_long_mode(place_label, LV_LABEL_LONG_DOT);
	lv_obj_set_width(place_label, lv_pct(100));
	lv_obj_set_height(place_label, lv_font_get_line_height(&font_ui_22));
	lv_obj_t *now = box(now_card);
	lv_obj_set_flex_flow(now, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(now, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(now, bp_pick(12, 20), 0);
	now_icon = lv_image_create(now);
	lv_obj_set_style_image_recolor_opa(now_icon, LV_OPA_COVER, 0);
	lv_obj_t *words = box(now);
	lv_obj_set_width(words, 0);
	lv_obj_set_flex_grow(words, 1);
	lv_obj_set_flex_flow(words, LV_FLEX_FLOW_COLUMN);
	now_label = label(words, &font_ui_64_bold, false);
	text_label = label(words, &font_ui_22, false);
	lv_label_set_long_mode(text_label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(text_label, lv_pct(100));
	facts = box(now_card);
	lv_obj_set_flex_flow(facts, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_style_pad_column(facts, bp_pick(12, 20), 0);
	lv_obj_set_style_pad_row(facts, 2, 0);
	today_label = label(facts, &font_ui_18, true);
	feels_label = label(facts, &font_ui_18, true);
	humidity_label = label(facts, &font_ui_18, true);
	wind_label = label(facts, &font_ui_18, true);

	build_hours(page);
	days_card = card(page);
	for (int i = 0; i < WEATHER_DAYS - 1; i++) {
		lv_obj_t *row = day_rows[i].row = box(days_card);
		lv_obj_set_height(row, bp_pick(28, 44));
		day_rows[i].name = label(row, &font_ui_22, false);
		lv_obj_align(day_rows[i].name, LV_ALIGN_LEFT_MID, 0, 0);
		day_rows[i].icon = lv_image_create(row);
		lv_obj_set_style_image_recolor_opa(day_rows[i].icon, LV_OPA_COVER, 0);
		lv_obj_align(day_rows[i].icon, LV_ALIGN_LEFT_MID, bp_pick(66, 130), 0);
		day_rows[i].rain = label(row, &font_ui_18, true);
		lv_obj_align(day_rows[i].rain, LV_ALIGN_LEFT_MID, bp_pick(96, 180), 0);
		day_rows[i].range = label(row, &font_ui_22, false);
		lv_obj_align(day_rows[i].range, LV_ALIGN_RIGHT_MID, 0, 0);
	}
	credit = label(page, &font_ui_14, true);
	lv_label_set_text(credit, CREDIT);
	lv_label_set_long_mode(credit, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(credit, lv_pct(100));
	lv_obj_set_style_text_align(credit, LV_TEXT_ALIGN_CENTER, 0);

	refresh_theme();
	theme_register_refresh(refresh_theme);
	refresh();
	lv_obj_add_event_cb(weather_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_timer_create(poll_cb, 1000, NULL);

	build_city_page(cfg);
}
