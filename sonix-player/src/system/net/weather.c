#include "weather.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/core/json.h"
#include "src/system/net/http.h"

#define SEARCH_URL "https://geocoding-api.open-meteo.com/v1/search"
#define REPORT_URL "https://api.open-meteo.com/v1/forecast"
#define TIMEOUT_SECS 20
#define MAX_BYTES (64 * 1024)

static const struct {
	int code;
	const char *text;
	weather_picture_t picture;
} CODES[] = {
	{0, "weather_clear", WEATHER_SUN},
	{1, "weather_mostly_clear", WEATHER_PARTLY},
	{2, "weather_partly_cloudy", WEATHER_PARTLY},
	{3, "weather_cloudy", WEATHER_CLOUD},
	{45, "weather_fog", WEATHER_FOG},
	{48, "weather_fog", WEATHER_FOG},
	{51, "weather_drizzle", WEATHER_RAIN},
	{53, "weather_drizzle", WEATHER_RAIN},
	{55, "weather_drizzle", WEATHER_RAIN},
	{56, "weather_freezing_rain", WEATHER_RAIN},
	{57, "weather_freezing_rain", WEATHER_RAIN},
	{61, "weather_rain", WEATHER_RAIN},
	{63, "weather_rain", WEATHER_RAIN},
	{65, "weather_heavy_rain", WEATHER_RAIN},
	{66, "weather_freezing_rain", WEATHER_RAIN},
	{67, "weather_freezing_rain", WEATHER_RAIN},
	{71, "weather_snow", WEATHER_SNOW},
	{73, "weather_snow", WEATHER_SNOW},
	{75, "weather_heavy_snow", WEATHER_SNOW},
	{77, "weather_snow", WEATHER_SNOW},
	{80, "weather_showers", WEATHER_RAIN},
	{81, "weather_showers", WEATHER_RAIN},
	{82, "weather_heavy_rain", WEATHER_RAIN},
	{85, "weather_snow", WEATHER_SNOW},
	{86, "weather_heavy_snow", WEATHER_SNOW},
	{95, "weather_storm", WEATHER_STORM},
	{96, "weather_storm", WEATHER_STORM},
	{97, "weather_storm", WEATHER_STORM},
	{99, "weather_storm", WEATHER_STORM},
};

// A code the service adds one day is shown as clouds rather than not at all.
static int find_code(int code) {
	int cloudy = 0;
	for (int i = 0; i < (int)(sizeof(CODES) / sizeof(CODES[0])); i++) {
		if (CODES[i].code == code) {
			return i;
		}
		if (CODES[i].code == 3) {
			cloudy = i;
		}
	}
	return cloudy;
}

const char *weather_text(int code) { return CODES[find_code(code)].text; }
weather_picture_t weather_picture(int code) { return CODES[find_code(code)].picture; }

// A number, or `fallback` where the service has none (it writes null).
static double number(const json_doc_t *doc, int tok, double fallback) {
	return tok >= 0 && doc->toks[tok].type == JSON_NUMBER ? json_double(doc, tok, fallback) : fallback;
}

static int whole(double value) { return (int)lround(value); }

int weather_parse_places(const char *json, weather_place_t *out, int max) {
	json_doc_t doc;
	if (!json_parse(json, &doc)) {
		return -1;
	}
	// No "results" at all is how it says that there are none.
	int list = json_get(&doc, json_root(&doc), "results"), count = 0;
	for (int i = 0; list >= 0 && i < json_len(&doc, list) && count < max; i++) {
		int item = json_at(&doc, list, i);
		weather_place_t *p = &out[count];
		memset(p, 0, sizeof(*p));
		p->latitude = number(&doc, json_get(&doc, item, "latitude"), NAN);
		p->longitude = number(&doc, json_get(&doc, item, "longitude"), NAN);
		if (isnan(p->latitude) || isnan(p->longitude) ||
			!json_obj_str(&doc, item, "name", p->name, sizeof(p->name)) || !p->name[0]) {
			continue;
		}
		char area[48] = "", country[48] = "";
		json_obj_str(&doc, item, "admin1", area, sizeof(area));
		json_obj_str(&doc, item, "country", country, sizeof(country));
		bool both = area[0] && country[0] && strcmp(area, p->name) != 0;
		snprintf(p->region, sizeof(p->region), "%s%s%s", both ? area : "", both ? ", " : "", country);
		count++;
	}
	json_free(&doc);
	return count;
}

// 0 Monday (Sakamoto's method).
static int weekday_of(int year, int month, int day) {
	static const int shift[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
	year -= month < 3;
	return (year + year / 4 - year / 100 + year / 400 + shift[month - 1] + day + 6) % 7;
}

bool weather_parse_report(const char *json, weather_report_t *out) {
	json_doc_t doc;
	if (!json_parse(json, &doc)) {
		return false;
	}
	weather_report_t r;
	memset(&r, 0, sizeof(r));
	int now = json_get(&doc, json_root(&doc), "current");
	double temperature = number(&doc, now >= 0 ? json_get(&doc, now, "temperature_2m") : -1, NAN);
	bool ok = !isnan(temperature);
	if (ok) {
		r.temperature = whole(temperature);
		r.feels = whole(number(&doc, json_get(&doc, now, "apparent_temperature"), temperature));
		r.humidity = whole(number(&doc, json_get(&doc, now, "relative_humidity_2m"), 0));
		r.wind = whole(number(&doc, json_get(&doc, now, "wind_speed_10m"), 0));
		r.code = whole(number(&doc, json_get(&doc, now, "weather_code"), 3));
		r.daylight = number(&doc, json_get(&doc, now, "is_day"), 1) != 0;
	}

	// One list per value, all in the order of the days.
	int days = json_get(&doc, json_root(&doc), "daily");
	if (ok && days >= 0) {
		int dates = json_get(&doc, days, "time"), codes = json_get(&doc, days, "weather_code");
		int highs = json_get(&doc, days, "temperature_2m_max"), lows = json_get(&doc, days, "temperature_2m_min");
		int rains = json_get(&doc, days, "precipitation_probability_max");
		for (int i = 0; dates >= 0 && i < json_len(&doc, dates) && r.day_count < WEATHER_DAYS; i++) {
			char date[16];
			int year, month, day;
			double high = number(&doc, highs >= 0 ? json_at(&doc, highs, i) : -1, NAN);
			double low = number(&doc, lows >= 0 ? json_at(&doc, lows, i) : -1, NAN);
			if (!json_str(&doc, json_at(&doc, dates, i), date, sizeof(date)) ||
				sscanf(date, "%d-%d-%d", &year, &month, &day) != 3 || month < 1 || month > 12 || isnan(high) || isnan(low)) {
				continue;
			}
			r.days[r.day_count++] = (weather_day_t){
				.month = month,
				.day = day,
				.weekday = weekday_of(year, month, day),
				.code = whole(number(&doc, codes >= 0 ? json_at(&doc, codes, i) : -1, 3)),
				.high = whole(high),
				.low = whole(low),
				.rain = whole(number(&doc, rains >= 0 ? json_at(&doc, rains, i) : -1, -1)),
			};
		}
	}
	int hours = json_get(&doc, json_root(&doc), "hourly");
	if (ok && hours >= 0) {
		int times = json_get(&doc, hours, "time"), codes = json_get(&doc, hours, "weather_code");
		int temperatures = json_get(&doc, hours, "temperature_2m"), lights = json_get(&doc, hours, "is_day");
		int rains = json_get(&doc, hours, "precipitation_probability");
		for (int i = 0; times >= 0 && i < json_len(&doc, times) && r.hour_count < WEATHER_HOURS; i++) {
			char at[24];
			int hour;
			double degrees = number(&doc, temperatures >= 0 ? json_at(&doc, temperatures, i) : -1, NAN);
			if (!json_str(&doc, json_at(&doc, times, i), at, sizeof(at)) || sscanf(at, "%*d-%*d-%*dT%d:", &hour) != 1 ||
				hour < 0 || hour > 23 || isnan(degrees)) {
				continue;
			}
			r.hours[r.hour_count++] = (weather_hour_t){
				.hour = hour,
				.code = whole(number(&doc, codes >= 0 ? json_at(&doc, codes, i) : -1, 3)),
				.temperature = whole(degrees),
				.rain = whole(number(&doc, rains >= 0 ? json_at(&doc, rains, i) : -1, -1)),
				.daylight = number(&doc, lights >= 0 ? json_at(&doc, lights, i) : -1, 1) != 0,
			};
		}
	}
	json_free(&doc);
	if (ok) {
		*out = r;
	}
	return ok;
}

static char *get(const char *url) {
	char *body = NULL;
	if (!http_get(url, &body, NULL, MAX_BYTES, TIMEOUT_SECS)) {
		const char *why = http_last_error();
		fprintf(stderr, "weather: no answer%s%s\n", why ? ": " : "", why ? why : "");
		return NULL;
	}
	return body;
}

int weather_search(const char *name, weather_place_t *out, int max) {
	char encoded[400], url[600];
	http_url_encode(name, encoded, sizeof(encoded));
	snprintf(url, sizeof(url), SEARCH_URL "?name=%s&count=%d&language=en&format=json", encoded, max);
	char *body = get(url);
	int count = body ? weather_parse_places(body, out, max) : -1;
	free(body);
	return count;
}

bool weather_fetch(const weather_place_t *place, weather_report_t *out) {
	char url[600];
	snprintf(url, sizeof(url),
			 REPORT_URL "?latitude=%.4f&longitude=%.4f"
						"&current=temperature_2m,apparent_temperature,relative_humidity_2m,is_day,weather_code,wind_speed_10m"
						"&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
						"&hourly=temperature_2m,weather_code,precipitation_probability,is_day"
						"&wind_speed_unit=ms&timezone=auto&forecast_days=%d&forecast_hours=%d",
			 place->latitude, place->longitude, WEATHER_DAYS, WEATHER_HOURS);
	char *body = get(url);
	bool ok = body && weather_parse_report(body, out);
	free(body);
	return ok;
}
