#include "worldclock.h"

#include <string.h>

#include "src/system/pim/calendardb.h"

enum { NONE, NORTH_AMERICA, EUROPE, AUSTRALIA, NEW_ZEALAND };

static const worldclock_city_t CITIES[] = {
	{"adelaide", "Adelaide", 570, AUSTRALIA},
	{"amsterdam", "Amsterdam", 60, EUROPE},
	{"anchorage", "Anchorage", -540, NORTH_AMERICA},
	{"apia", "Apia", 780, NONE},
	{"athens", "Athens", 120, EUROPE},
	{"auckland", "Auckland", 720, NEW_ZEALAND},
	{"azores", "Azores", -60, EUROPE},
	{"bangkok", "Bangkok", 420, NONE},
	{"beijing", "Beijing", 480, NONE},
	{"berlin", "Berlin", 60, EUROPE},
	{"brisbane", "Brisbane", 600, NONE},
	{"buenos_aires", "Buenos Aires", -180, NONE},
	{"chicago", "Chicago", -360, NORTH_AMERICA},
	{"darwin", "Darwin", 570, NONE},
	{"denver", "Denver", -420, NORTH_AMERICA},
	{"dhaka", "Dhaka", 360, NONE},
	{"dubai", "Dubai", 240, NONE},
	{"fiji", "Fiji", 720, NONE},
	{"halifax", "Halifax", -240, NORTH_AMERICA},
	{"hanoi", "Hanoi", 420, NONE},
	{"helsinki", "Helsinki", 120, EUROPE},
	{"hong_kong", "Hong Kong", 480, NONE},
	{"honolulu", "Honolulu", -600, NONE},
	{"istanbul", "Istanbul", 180, NONE},
	{"jakarta", "Jakarta", 420, NONE},
	{"johannesburg", "Johannesburg", 120, NONE},
	{"kabul", "Kabul", 270, NONE},
	{"karachi", "Karachi", 300, NONE},
	{"kathmandu", "Kathmandu", 345, NONE},
	{"kyiv", "Kyiv", 120, EUROPE},
	{"lima", "Lima", -300, NONE},
	{"lisbon", "Lisbon", 0, EUROPE},
	{"london", "London", 0, EUROPE},
	{"los_angeles", "Los Angeles", -480, NORTH_AMERICA},
	{"madrid", "Madrid", 60, EUROPE},
	{"melbourne", "Melbourne", 600, AUSTRALIA},
	{"mexico_city", "Mexico City", -360, NONE},
	{"moscow", "Moscow", 180, NONE},
	{"nairobi", "Nairobi", 180, NONE},
	{"new_delhi", "New Delhi", 330, NONE},
	{"new_york", "New York", -300, NORTH_AMERICA},
	{"noumea", "Nouméa", 660, NONE},
	{"paris", "Paris", 60, EUROPE},
	{"perth", "Perth", 480, NONE},
	{"reykjavik", "Reykjavik", 0, NONE},
	{"rome", "Rome", 60, EUROPE},
	{"seoul", "Seoul", 540, NONE},
	{"singapore", "Singapore", 480, NONE},
	{"st_johns", "St. John's", -210, NORTH_AMERICA},
	{"sydney", "Sydney", 600, AUSTRALIA},
	{"sao_paulo", "São Paulo", -180, NONE},
	{"taipei", "Taipei", 480, NONE},
	{"tehran", "Tehran", 210, NONE},
	{"tokyo", "Tokyo", 540, NONE},
	{"toronto", "Toronto", -300, NORTH_AMERICA},
	{"vancouver", "Vancouver", -480, NORTH_AMERICA},
	{"warsaw", "Warsaw", 60, EUROPE},
	{"yangon", "Yangon", 390, NONE},
};

int worldclock_count(void) { return (int)(sizeof(CITIES) / sizeof(CITIES[0])); }

const worldclock_city_t *worldclock_city(int index) {
	return index >= 0 && index < worldclock_count() ? &CITIES[index] : NULL;
}

int worldclock_find(const char *id) {
	for (int i = 0; i < worldclock_count(); i++) {
		if (strcmp(CITIES[i].id, id) == 0) {
			return i;
		}
	}
	return -1;
}

// The `nth` Sunday of a month, or with -1 its last, in days from 1970.
static int sunday(int year, int month, int nth) {
	if (nth < 0) {
		int last = calendardb_day(month == 12 ? year + 1 : year, month % 12 + 1, 1) - 1;
		return last - calendardb_weekday(last);
	}
	int first = calendardb_day(year, month, 1);
	return first + (7 - calendardb_weekday(first)) % 7 + 7 * (nth - 1);
}

int worldclock_offset(const worldclock_city_t *city, time_t utc) {
	struct tm tm;
	gmtime_r(&utc, &tm);
	int year = tm.tm_year + 1900;
	long long now = utc, minute = 60, day = 86400;
	long long from, to; // summer in the north; in the south, the winter between two
	switch (city->summer) {
	case NORTH_AMERICA: // from and to two in the morning by the clock in force
		from = sunday(year, 3, 2) * day + (120 - city->minutes) * minute;
		to = sunday(year, 11, 1) * day + (60 - city->minutes) * minute;
		return city->minutes + (now >= from && now < to ? 60 : 0);
	case EUROPE: // everywhere at once, at one UTC
		from = sunday(year, 3, -1) * day + 60 * minute;
		to = sunday(year, 10, -1) * day + 60 * minute;
		return city->minutes + (now >= from && now < to ? 60 : 0);
	case AUSTRALIA: // at two by the winter clock
		from = sunday(year, 4, 1) * day + (120 - city->minutes) * minute;
		to = sunday(year, 10, 1) * day + (120 - city->minutes) * minute;
		return city->minutes + (now >= from && now < to ? 0 : 60);
	case NEW_ZEALAND:
		from = sunday(year, 4, 1) * day + (120 - city->minutes) * minute;
		to = sunday(year, 9, -1) * day + (120 - city->minutes) * minute;
		return city->minutes + (now >= from && now < to ? 0 : 60);
	default:
		return city->minutes;
	}
}
