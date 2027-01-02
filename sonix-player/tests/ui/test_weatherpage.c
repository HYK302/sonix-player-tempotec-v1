// The Weather pages, pressed as a finger would: a place looked up and chosen,
// its weather asked for once and again when it is old, failures, no network, a
// place changed while an answer is on its way. Every theme and every language.
//
//     test_weatherpage <language dir> [prefix for .ppm screenshots]
//
// Real: weatherpage.c, the parsers of weather.c, the rows, keyboard, theme,
// icons and translations. Fake: the network (answers kept from the service),
// the Wi-Fi and page navigation.

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "lvgl/lvgl.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/wireless/wifisettings.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/net/http.h"
#include "src/system/net/wifi.h"

static int64_t fake_ms = 1000000;
static int fake_clock_gettime(clockid_t id, struct timespec *ts) {
	(void)id;
	ts->tv_sec = (time_t)(fake_ms / 1000);
	ts->tv_nsec = (long)(fake_ms % 1000) * 1000000L;
	return 0;
}
#define clock_gettime fake_clock_gettime
#include "src/gui/weather/weatherpage.c"
#undef clock_gettime

static const char SEOUL[] =
	"{\"results\":[{\"id\":1835848,\"name\":\"Seoul\",\"latitude\":37.566,\"longitude\":126.9784,\"country\":\"South Korea\",\"admin1\":\"Seoul\"},"
	"{\"id\":6730280,\"name\":\"S\\u00e9oul\\u00e9o\",\"latitude\":10.85006,\"longitude\":14.10217,\"country\":\"Cameroon\",\"admin1\":\"Far North\"},"
	"{\"id\":3,\"name\":\"Nowhere\",\"longitude\":1}],\"generationtime_ms\":0.07}";
static const char REPORT[] =
	"{\"latitude\":37.55,\"longitude\":127.0,\"current_units\":{\"temperature_2m\":\"C\"},\"current\":{\"time\":\"2026-12-30T21:15\","
	"\"interval\":900,\"temperature_2m\":-1.6,\"apparent_temperature\":-5.2,\"relative_humidity_2m\":74,\"is_day\":0,\"weather_code\":1,"
	"\"wind_speed_10m\":1.4},\"daily_units\":{\"time\":\"iso8601\"},\"daily\":{\"time\":[\"2026-12-30\",\"2026-12-31\",\"2027-01-01\","
	"\"2027-01-02\",\"2027-01-03\",\"2027-01-04\"],\"weather_code\":[3,73,95,0,45,3],\"temperature_2m_max\":[4.4,2.6,-6.8,-2.8,-0.4,1],"
	"\"temperature_2m_min\":[-5.6,-7.6,-13.1,-10.1,-11.6,-8],\"precipitation_probability_max\":[2,80,100,0,null,12]}"
	",\"hourly\":{\"time\":[\"2026-12-30T21:00\",\"2026-12-30T22:00\",\"2026-12-30T23:00\",\"2026-12-31T00:00\",\"2026-12-31T01:00\",\"2026-12-31T02:00\",\"2026-12-31T03:00\",\"2026-12-31T04:00\",\"2026-12-31T05:00\",\"2026-12-31T06:00\",\"2026-12-31T07:00\",\"2026-12-31T08:00\",\"2026-12-31T09:00\",\"2026-12-31T10:00\",\"2026-12-31T11:00\",\"2026-12-31T12:00\",\"2026-12-31T13:00\",\"2026-12-31T14:00\",\"2026-12-31T15:00\",\"2026-12-31T16:00\",\"2026-12-31T17:00\",\"2026-12-31T18:00\",\"2026-12-31T19:00\",\"2026-12-31T20:00\",\"2026-12-31T21:00\",\"2026-12-31T22:00\"],"
	"\"temperature_2m\":[-1.6,-2.4,-3.1,null,-4.0,-3.6,-3.2,-2.8,-2.4,-2.0,-1.6,-1.2,-0.8,-0.4,0.0,0.4,0.8,1.2,1.6,2.0,2.4,2.8,3.2,3.6,4.0,4.4],"
	"\"weather_code\":[1,3,71,71,3,3,3,3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"
	"\"precipitation_probability\":[0,12,80,80,100,null,null,null,null,null,null,null,null,null,null,null,null,null,null,null,null,null,null,null,null,null],\"is_day\":[0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,1,1,1,1,1,0,0,0,0,0,0]}}";

// ---- the network ----------------------------------------------------------

static bool connected = true, broken;
static int asked;
static char last_url[600];
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER; // held: the answer is still on its way
bool http_get(const char *url, char **out, size_t *out_len, size_t limit, int timeout_secs) {
	(void)out_len;
	(void)limit;
	assert(timeout_secs > 0 && !strncmp(url, "https://", 8));
	pthread_mutex_lock(&gate);
	snprintf(last_url, sizeof(last_url), "%s", url);
	asked++;
	bool ok = !broken;
	pthread_mutex_unlock(&gate);
	if (ok) {
		*out = strdup(!strstr(url, "/search?") ? REPORT : strstr(url, "name=zz") ? "{\"generationtime_ms\":0.1}" : SEOUL);
	}
	return ok;
}
const char *http_last_error(void) { return NULL; }
char *http_url_encode(const char *in, char *out, size_t size) {
	size_t used = 0;
	for (; *in && used + 4 < size; in++) {
		used += (size_t)snprintf(out + used, size - used, *in == ' ' ? "%%20" : "%c", *in);
	}
	return out;
}
void wifi_get_status(wifi_status_t *out) {
	memset(out, 0, sizeof(*out));
	if (connected) {
		out->state = WIFI_STATE_CONNECTED;
		snprintf(out->ip, sizeof(out->ip), "10.0.0.2");
	}
}
void thread_be_background(const char *name) { (void)name; }

static pthread_mutex_t post_lock = PTHREAD_MUTEX_INITIALIZER;
static void (*posted[4])(void *);
static void *posted_with[4];
static int post_count;
bool gui_post(void (*cb)(void *), void *user) {
	pthread_mutex_lock(&post_lock);
	bool room = post_count < 4;
	if (room) {
		posted[post_count] = cb;
		posted_with[post_count++] = user;
	}
	pthread_mutex_unlock(&post_lock);
	return room;
}
static bool deliver(void) {
	pthread_mutex_lock(&post_lock);
	void (*cb)(void *) = post_count ? posted[0] : NULL;
	void *user = posted_with[0];
	if (cb) {
		post_count--;
		memmove(posted, posted + 1, sizeof(posted) - sizeof(posted[0]));
		memmove(posted_with, posted_with + 1, sizeof(posted_with) - sizeof(posted_with[0]));
	}
	pthread_mutex_unlock(&post_lock);
	if (cb) {
		cb(user);
	}
	return cb != NULL;
}

// ---- the rest of the player -----------------------------------------------

lv_obj_t *wifisettings_screen;
void switch_screen(lv_obj_t *screen) { lv_screen_load(screen); }
void switch_screen_return_to(lv_obj_t *screen) { lv_screen_load(screen); }
static int page_presses; // each of them could become the way back
static void page_pressed_cb(lv_event_t *e) { (void)e; page_presses++; }
void switcher_attach_back_gesture(lv_obj_t *obj) { lv_obj_add_event_cb(obj, page_pressed_cb, LV_EVENT_PRESSED, NULL); }
static bool h24 = true;
bool clock_use_24h(void) { return h24; }
void switcher_mark_fresh_start(lv_obj_t *obj) { (void)obj; }
bool switcher_back_drag_active(void) { return false; }
void player_sheet_attach_drag(lv_obj_t *obj, bool opening) { (void)obj; (void)opening; }
bool player_sheet_drag_active(void) { return false; }
void popover_show(lv_obj_t *anchor, const popover_item_t *items, int count) { (void)anchor; (void)items; (void)count; }
void bootlogo_set(int choice, bool dark) { (void)choice; (void)dark; }
bool bootpic_present(void) { return false; }
void fonts_register_change(void (*cb)(void)) { (void)cb; }
int fonts_text_size(void) { return FONTS_TEXT_NORMAL; }

lv_font_t font_ui_14, font_ui_16, font_ui_18, font_ui_20, font_ui_20_bold, font_ui_22, font_ui_22_bold, font_ui_24,
	font_ui_24_bold, font_ui_26, font_ui_28, font_ui_32, font_ui_64_bold;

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
		fake_ms += 50;
		lv_timer_handler();
	}
}
static lv_point_t finger;
static bool finger_down;
static void finger_cb(lv_indev_t *indev, lv_indev_data_t *data) {
	(void)indev;
	data->point = finger;
	data->state = finger_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void swipe(lv_obj_t *from, int dx, int dy) {
	lv_area_t a;
	lv_obj_get_coords(from, &a);
	lv_point_t start = {120, (a.y1 + a.y2) / 2};
	finger = start;
	finger_down = true;
	pass(100);
	for (int i = 1; i <= 10; i++) {
		finger = (lv_point_t){start.x + dx * i / 10, start.y + dy * i / 10};
		pass(50);
	}
	pass(300); // held still, so that nothing is thrown
	finger_down = false;
	pass(1000);
}
static void answer(void) {
	for (int i = 0; !deliver(); i++) {
		assert(i < 5000);
		usleep(1000);
	}
	pass(100);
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

static bool shows(lv_obj_t *obj) {
	for (; obj; obj = lv_obj_get_parent(obj)) {
		if (lv_obj_is_hidden(obj)) {
			return false;
		}
	}
	return true;
}
static bool says(lv_obj_t *label, const char *text) { return shows(label) && !strcmp(lv_label_get_text(label), text); }

static void look_up(const char *text) {
	lv_obj_send_event(field, LV_EVENT_CLICKED, NULL);
	assert(keyboard_is_visible(keyboard));
	lv_textarea_set_text(field, text);
	search_cb(NULL);
}

// Nothing in a row of days runs into its neighbour, nor any text out of its card.
static void check_layout(void) {
	lv_obj_update_layout(weather_screen);
	lv_obj_t *texts[] = {place_label, now_label, text_label, feels_label, humidity_label, wind_label, credit};
	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		lv_area_t a;
		lv_obj_get_coords(texts[i], &a);
		if (!shows(texts[i]) || a.x1 < 6 || a.x2 >= 234) {
			fprintf(stderr, "%s: \"%s\" at %d..%d\n", lang_current(), lv_label_get_text(texts[i]), (int)a.x1, (int)a.x2);
			assert(!"a text does not fit");
		}
	}
	for (int i = 0; i < report.hour_count; i++) {
		lv_obj_t *inside[] = {hour_cells[i].time, hour_cells[i].icon, hour_cells[i].temperature, hour_cells[i].rain};
		for (int k = 0; k < 4; k++) {
			assert(lv_obj_get_width(inside[k]) <= lv_obj_get_width(hour_cells[i].cell) - 2);
		}
	}
	for (int i = 0; i + 1 < report.day_count; i++) {
		lv_area_t name, icon, rain, range;
		lv_obj_get_coords(day_rows[i].name, &name);
		lv_obj_get_coords(day_rows[i].icon, &icon);
		lv_obj_get_coords(day_rows[i].rain, &rain);
		lv_obj_get_coords(day_rows[i].range, &range);
		assert(name.x1 >= 6 && name.x2 < icon.x1 && icon.x2 < rain.x1 && rain.x2 < range.x1 && range.x2 < 234);
	}
}

static void test_parsers(void) {
	weather_place_t p[WEATHER_PLACES];
	assert(weather_parse_places(SEOUL, p, WEATHER_PLACES) == 2); // the one without a latitude is left out
	assert(!strcmp(p[0].name, "Seoul") && !strcmp(p[0].region, "South Korea") && p[0].latitude == 37.566);
	assert(!strcmp(p[1].name, "S\xc3\xa9oul\xc3\xa9o") && !strcmp(p[1].region, "Far North, Cameroon"));
	assert(weather_parse_places(SEOUL, p, 1) == 1);
	assert(weather_parse_places("{\"generationtime_ms\":0.1}", p, 8) == 0);
	assert(weather_parse_places("<html>", p, 8) == -1);

	weather_report_t r;
	assert(weather_parse_report(REPORT, &r));
	assert(r.temperature == -2 && r.feels == -5 && r.humidity == 74 && r.wind == 1 && r.code == 1 && !r.daylight);
	assert(r.day_count == 5 && r.days[0].weekday == 2 && r.days[0].month == 12 && r.days[0].day == 30); // a Wednesday
	assert(r.days[2].weekday == 4 && r.days[2].month == 1 && r.days[2].low == -13 && r.days[2].rain == 100);
	assert(r.days[4].rain == -1 && r.days[4].high == 0);
	// The hour without a temperature is left out, and there are never too many.
	assert(r.hour_count == 24 && r.hours[0].hour == 21 && r.hours[0].temperature == -2 && !r.hours[0].daylight);
	assert(r.hours[2].hour == 23 && r.hours[2].code == 71 && r.hours[2].rain == 80 && r.hours[3].hour == 1);
	assert(r.hours[4].rain == -1 && r.hours[10].hour == 8 && r.hours[10].daylight && r.hours[23].hour == 21);
	r.temperature = 99;
	assert(!weather_parse_report("{\"error\":true,\"reason\":\"x\"}", &r) && !weather_parse_report("", &r) &&
		   !weather_parse_report("{\"current\":{\"temperature_2m\":null}}", &r) && r.temperature == 99);
	assert(weather_parse_report("{\"current\":{\"temperature_2m\":3},\"daily\":{\"time\":[\"x\",7]}}", &r) && r.day_count == 0 && r.hour_count == 0);
	assert(weather_parse_report("{\"current\":{\"temperature_2m\":3},\"hourly\":{\"time\":[\"x\",7,\"2026-12-30T99:00\"],\"temperature_2m\":[1,2,3]}}", &r) && r.hour_count == 0);
	for (int code = -1; code < 120; code++) {
		assert(strcmp(tr(weather_text(code)), weather_text(code)) != 0 && picture(code, true, true) && picture(code, false, false));
	}
}

int main(int argc, char **argv) {
	assert(argc > 1);
	shot_prefix = argc > 2 ? argv[2] : NULL;
	char dir[] = "/tmp/sonix-weatherpage-XXXXXX";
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
	font_ui_64_bold = lv_font_montserrat_36;
	lv_init();
	lv_display_t *disp = lv_display_create(240, 320);
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(disp, framebuffer, NULL, sizeof(framebuffer), LV_DISPLAY_RENDER_MODE_DIRECT);
	lv_display_set_flush_cb(disp, flush_cb);
	theme_init();
	theme_set_kind(THEME_KIND_AMBER_ON_BLACK);

	gui_config_t cfg = {.screen_width = 240, .screen_height = 320, .padding = 6, .top_bar_height = 24, .sd_root_path = dir};
	lv_obj_t *other = lv_obj_create(NULL);
	weather_screen = lv_obj_create(NULL);
	weathercity_screen = lv_obj_create(NULL);
	wifisettings_screen = lv_obj_create(NULL);
	weatherpage_init(&cfg);
	test_parsers();

	// No place yet: the way to choose one, and nothing asked of the network,
	// neither here nor on any other page.
	pass(3000);
	switch_screen(weather_screen);
	pass(3000);
	int none;
	const lv_image_dsc_t *no_mask;
	assert(!weatherpage_current(&none, &no_mask, false));
	assert(asked == 0 && shows(choose_row) && !shows(notice) && !shows(now_card) && !shows(credit));
	shot("empty");
	lv_obj_send_event(choose_row, LV_EVENT_CLICKED, NULL);
	assert(lv_screen_active() == weathercity_screen && keyboard_is_visible(keyboard));
	shot("keys");

	// Looking it up.
	look_up("   ");
	assert(searching == 0 && keyboard_is_visible(keyboard));
	look_up("zz");
	assert(!keyboard_is_visible(keyboard) && says(list_notice, tr("loading")));
	answer();
	assert(says(list_notice, tr("no_results")) && !shows(place_rows[0]));
	broken = true;
	look_up("Seoul");
	answer();
	assert(says(list_notice, tr("weather_failed")));
	broken = connected = false;
	look_up("Seoul");
	assert(searching == 0 && says(list_notice, tr("enable_wi_fi_first")));
	connected = true;
	look_up(" New Seoul ");
	answer();
	assert(strstr(last_url, "name=New%20Seoul&") && !shows(list_notice) && shows(place_rows[1]) && !shows(place_rows[2]));
	assert(says(settingsrow_name_label(place_rows[0]), "Seoul, South Korea"));
	shot("places");
	// Two questions at once: the answer to the first does not show.
	pthread_mutex_lock(&gate);
	look_up("Seoul");
	look_up("zz");
	pthread_mutex_unlock(&gate);
	answer();
	answer();
	assert(says(list_notice, tr("no_results")) && searching == 0);
	look_up("Seoul");
	answer();

	// Chosen: its weather, and it is remembered.
	asked = 0;
	lv_obj_send_event(place_rows[0], LV_EVENT_CLICKED, NULL);
	assert(lv_screen_active() == weather_screen && says(notice, tr("loading")) && !shows(choose_row));
	answer();
	assert(asked == 1 && strstr(last_url, "latitude=37.5660&longitude=126.9784&") && !shows(notice));
	assert(says(place_label, "Seoul") && says(now_label, "-2°C") && says(text_label, "Mostly clear"));
	assert(says(feels_label, "Feels like -5°") && says(humidity_label, "Humidity 74%") && says(wind_label, "Wind 1 m/s"));
	assert(says(day_rows[0].name, "Thu 31") && says(day_rows[0].rain, "80%") && says(day_rows[0].range, "-8° / 3°"));
	assert(says(day_rows[3].rain, "") && says(credit, CREDIT) && says(today_label, "-6° / 4°"));

	// The hours: in the clock's own way of writing them, and moved sideways by a
	// finger that goes neither back nor down the page.
	assert(says(hour_cells[0].time, "21:00") && says(hour_cells[0].temperature, "-2°") && says(hour_cells[0].rain, ""));
	assert(says(hour_cells[2].rain, "80%") && strstr(last_url, "&forecast_hours=24"));
	lv_indev_t *indev = lv_indev_create();
	lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(indev, finger_cb);
	lv_obj_t *page = lv_obj_get_parent(hours_card);
	page_presses = 0;
	swipe(strip, -100, 4);
	int moved = lv_obj_get_scroll_x(strip);
	assert(moved > 60 && lv_obj_get_scroll_y(page) == 0 && page_presses == 0);
	shot("swiped");
	swipe(strip, 60, 0);
	assert(lv_obj_get_scroll_x(strip) < moved - 30 && page_presses == 0);
	for (int i = 0; i < 20; i++) swipe(strip, -110, 0);
	lv_area_t last, seen;
	lv_obj_get_coords(hour_cells[WEATHER_HOURS - 1].cell, &last);
	lv_obj_get_coords(strip, &seen);
	assert(last.x2 <= seen.x2 && lv_obj_get_scroll_right(strip) == 0); // the last one can be reached
	swipe(strip, 0, -80); // up and down it moves the page
	assert(lv_obj_get_scroll_y(page) > 30);
	lv_obj_scroll_to_y(page, 0, LV_ANIM_OFF);
	switch_screen(other);
	h24 = false;
	switch_screen(weather_screen);
	assert(lv_obj_get_scroll_x(strip) == 0 && says(hour_cells[0].time, "9 PM") && says(hour_cells[3].time, "1 AM"));
	shot("twelve");
	h24 = true;
	show_report();
	fake_ms = report_at; // the finger took its time
	assert(!strcmp(config_get("weather", "place", ""), "Seoul"));
	load_place();
	assert(place.latitude == 37.566 && place.longitude == 126.9784);

	// Asked again when it is old, while the page is open and not otherwise.
	pass(FRESH_MS - 5000);
	assert(asked == 1);
	switch_screen(other);
	pass(60000);
	assert(asked == 1);
	broken = true;
	switch_screen(weather_screen);
	answer(); // what it had stays up
	assert(asked == 2 && shows(now_card) && !shows(notice));
	pass(RETRY_MS - 5000);
	assert(asked == 2);
	broken = false;
	pass(6000);
	answer();
	assert(asked == 3 && !failed);

	// Hours asleep count too, though LVGL's ticks stood still meanwhile.
	switch_screen(other);
	fake_ms += 8 * 3600 * 1000;
	switch_screen(weather_screen);
	answer();
	assert(asked == 4);

	// Under the charging clock it is kept up to date with no page open, tried
	// again less often, and not told once it is an hour old.
	int degrees = 0;
	const lv_image_dsc_t *mask = NULL;
	switch_screen(other);
	assert(weatherpage_current(&degrees, &mask, false) && degrees == -2 && mask == &icon_weather_partly_night_small);
	assert(asked == 4 && weatherpage_current(&degrees, &mask, true) && mask == &icon_weather_partly_night);
	fake_ms += FRESH_MS;
	assert(weatherpage_current(&degrees, &mask, false) && fetching); // the last one until the next is here
	answer();
	assert(asked == 5);
	broken = true;
	fake_ms += OLD_MS - 1000;
	assert(weatherpage_current(&degrees, &mask, false));
	answer();
	assert(asked == 6 && failed);
	fake_ms += 1000;
	assert(!weatherpage_current(&degrees, &mask, false) && !fetching);
	fake_ms += CLOCK_RETRY_MS;
	broken = false;
	assert(!weatherpage_current(&degrees, &mask, false) && fetching);
	answer();
	assert(asked == 7 && weatherpage_current(&degrees, &mask, false));
	connected = false;
	fake_ms += OLD_MS;
	assert(!weatherpage_current(&degrees, &mask, false) && !fetching);
	connected = true;

	// A place without an answer says so, and without a network leads to it.
	broken = true;
	place = (weather_place_t){.name = "Elsewhere", .latitude = 1, .longitude = 2};
	have_report = false;
	switch_screen(other);
	switch_screen(weather_screen);
	answer();
	assert(says(notice, tr("weather_failed")) && !shows(now_card));
	connected = false;
	pass(1100);
	assert(says(notice, tr("enable_wi_fi_first")) && shows(wifi_row));
	shot("offline");
	lv_obj_send_event(wifi_row, LV_EVENT_CLICKED, NULL);
	assert(lv_screen_active() == wifisettings_screen);

	// Another place chosen while the answer for the last one is on its way: that
	// answer is dropped and the new place asked for.
	connected = true;
	broken = false;
	pthread_mutex_lock(&gate);
	switch_screen(weather_screen);
	assert(fetching);
	place = (weather_place_t){.name = "Third", .latitude = 5, .longitude = 6};
	pthread_mutex_unlock(&gate);
	answer();
	assert(!have_report && fetching);
	answer();
	assert(have_report && strstr(last_url, "latitude=5.0000&longitude=6.0000&") && says(place_label, "Third"));

	// The widest there is, in every language; then every theme.
	report.temperature = report.feels = -28;
	report.humidity = 100;
	report.wind = 38;
	for (int i = 0; i < WEATHER_DAYS; i++) {
		report.days[i] = (weather_day_t){.month = 12, .day = 27 + i, .weekday = (i + 6) % 7, .code = 63, .high = -18, .low = -28, .rain = 100};
	}
	for (int i = 0; i < WEATHER_HOURS; i++) {
		report.hours[i] = (weather_hour_t){.hour = i, .code = 63, .temperature = -28, .rain = 100};
	}
	snprintf(place.name, sizeof(place.name), "Llanfairpwllgwyngyllgogerychwyrndrobwllllantysiliogogogoch");
	const char *names[16];
	int languages = lang_list(names, 16);
	assert(languages == 12);
	for (int l = 0; l < languages; l++) {
		assert(lang_set(names[l]));
		for (int code = 0; code < 100; code++) {
			report.code = code;
			show_report();
			check_layout();
		}
		for (int day = 0; day < 7; day++) {
			report.days[1].weekday = day;
			h24 = day % 2;
			show_report();
			check_layout();
		}
		assert(strcmp(tr("weather"), "weather") != 0 && strcmp(tr("weather_choose_place"), "weather_choose_place") != 0);
	}
	h24 = true;
	assert(lang_set("English"));
	assert(weather_parse_report(REPORT, &report));
	snprintf(place.name, sizeof(place.name), "Seoul");
	for (int kind = THEME_KIND_DARK; kind < THEME_KIND_CUSTOM; kind++) {
		theme_set_kind((theme_kind_t)kind);
		show_report();
		char name[32];
		snprintf(name, sizeof(name), "weather-%d", kind);
		shot(name);
	}
	lv_obj_scroll_to_view_recursive(credit, LV_ANIM_OFF);
	shot("end");

	lv_deinit();
	unlink(path);
	rmdir(dir);
	printf("PASS weather page\n");
	return 0;
}
