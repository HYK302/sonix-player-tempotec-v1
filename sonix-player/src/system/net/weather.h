#ifndef WEATHER_H
#define WEATHER_H

#include <stdbool.h>

// The weather, from Open-Meteo: no account and no key. Free for non-commercial
// use, on the condition that a page showing its data names it.
//
// weather_search() and weather_fetch() block on the network, so they belong on
// a worker thread. The two parsers are apart from them for the tests.

#define WEATHER_DAYS 5
#define WEATHER_HOURS 24
#define WEATHER_PLACES 8

typedef struct {
	char name[64];
	char region[96]; // "Gyeonggi-do, South Korea"; may be empty
	double latitude, longitude;
} weather_place_t;

typedef struct {
	int month, day; // 1-12, 1-31
	int weekday;	// 0 Monday
	int code;		// WMO weather code
	int high, low;	// degrees Celsius
	int rain;		// chance of it in percent, -1 unknown
} weather_day_t;

typedef struct {
	int hour; // 0-23, of the place
	int code;
	int temperature;
	int rain; // as above
	bool daylight;
} weather_hour_t;

typedef struct {
	int temperature, feels; // degrees Celsius
	int humidity;			// percent
	int wind;				// metres per second
	int code;
	bool daylight;
	int day_count;
	weather_day_t days[WEATHER_DAYS]; // today first
	int hour_count;
	weather_hour_t hours[WEATHER_HOURS]; // the one under way first
} weather_report_t;

typedef enum {
	WEATHER_SUN,
	WEATHER_PARTLY,
	WEATHER_CLOUD,
	WEATHER_FOG,
	WEATHER_RAIN,
	WEATHER_SNOW,
	WEATHER_STORM,
} weather_picture_t;

// Places by that name. How many, 0 for none, -1 when the service gave no answer.
int weather_search(const char *name, weather_place_t *out, int max);
bool weather_fetch(const weather_place_t *place, weather_report_t *out);

int weather_parse_places(const char *json, weather_place_t *out, int max);
bool weather_parse_report(const char *json, weather_report_t *out);

// What a code means: a tag of the language files, and the picture for it.
const char *weather_text(int code);
weather_picture_t weather_picture(int code);

#endif /* WEATHER_H */
