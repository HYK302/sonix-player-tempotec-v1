#include "calendardb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "src/system/pim/pimfile.h"

#define EVENTS_MAX 1500
#define SKIPS_MAX 8
#define SCAN_MAX 4000 // occurrences gone through before a counted rule is given up on

typedef enum { ONCE, DAILY, WEEKLY, MONTHLY, YEARLY } freq_t;

typedef struct {
	char title[96];
	char place[64];
	int day;	// the first
	int length; // in days, 1 for all but the long ones
	int minute;
	freq_t freq;
	int interval;
	int until; // the last day it may fall on, or 0
	int count; // how many times, or 0
	unsigned char weekdays; // bit 0 is Sunday; 0: the day it starts on
	signed char nth;		// of a month's weekdays: 2 the second, -1 the last, 0 by date
	unsigned uid;
	int replaces; // the day of a series this one stands in for, or 0
	int skips[SKIPS_MAX];
	int skip_count;
} event_t;

static event_t *events;
static int event_count, event_room;
static unsigned loaded_sum;
static bool loaded;

int calendardb_day(int y, int m, int d) {
	y -= m <= 2;
	int era = (y >= 0 ? y : y - 399) / 400;
	int yoe = y - era * 400;
	int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

void calendardb_date(int day, int *year, int *month, int *dom) {
	int z = day + 719468;
	int era = (z >= 0 ? z : z - 146096) / 146097;
	int doe = z - era * 146097;
	int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	int mp = (5 * doy + 2) / 153;
	*dom = doy - (153 * mp + 2) / 5 + 1;
	*month = mp < 10 ? mp + 3 : mp - 9;
	*year = yoe + era * 400 + (*month <= 2);
}

int calendardb_weekday(int day) { return ((day + 4) % 7 + 7) % 7; }

static int days_in(int year, int month) {
	return calendardb_day(month == 12 ? year + 1 : year, month == 12 ? 1 : month + 1, 1) -
		   calendardb_day(year, month, 1);
}

// "20270102", "20270102T090000" or with a Z at the end, which is UTC and is
// turned into the player's own time. A zone by name is taken as it is written.
static bool when(const char *value, int *day, int *minute) {
	int y, m, d, hh = 0, mm = 0;
	if (sscanf(value, "%4d%2d%2d", &y, &m, &d) != 3 || m < 1 || m > 12 || d < 1 || d > 31) {
		return false;
	}
	const char *t = strchr(value, 'T');
	*minute = -1;
	if (t && sscanf(t + 1, "%2d%2d", &hh, &mm) == 2) {
		*minute = hh * 60 + mm;
		if (strchr(t, 'Z')) {
			time_t at = (time_t)calendardb_day(y, m, d) * 86400 + *minute * 60;
			struct tm local;
			if (localtime_r(&at, &local)) {
				y = local.tm_year + 1900, m = local.tm_mon + 1, d = local.tm_mday;
				*minute = local.tm_hour * 60 + local.tm_min;
			}
		}
	}
	*day = calendardb_day(y, m, d);
	return true;
}

static void rule(event_t *ev, char *value) {
	static const char *const DAYS[7] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
	char *save = NULL;
	for (char *part = strtok_r(value, ";", &save); part; part = strtok_r(NULL, ";", &save)) {
		char *eq = strchr(part, '=');
		if (!eq) {
			continue;
		}
		*eq++ = '\0';
		if (strcasecmp(part, "FREQ") == 0) {
			ev->freq = !strcasecmp(eq, "DAILY")		? DAILY
					   : !strcasecmp(eq, "WEEKLY")	? WEEKLY
					   : !strcasecmp(eq, "MONTHLY") ? MONTHLY
					   : !strcasecmp(eq, "YEARLY")	? YEARLY
													: ONCE;
		} else if (strcasecmp(part, "INTERVAL") == 0) {
			ev->interval = atoi(eq);
		} else if (strcasecmp(part, "COUNT") == 0) {
			ev->count = atoi(eq);
		} else if (strcasecmp(part, "UNTIL") == 0) {
			int minute;
			when(eq, &ev->until, &minute);
		} else if (strcasecmp(part, "BYDAY") == 0) {
			ev->nth = (signed char)atoi(eq);
			for (int i = 0; i < 7; i++) {
				if (strstr(eq, DAYS[i])) {
					ev->weekdays |= (unsigned char)(1u << i);
				}
			}
		}
	}
	if (ev->interval < 1) {
		ev->interval = 1;
	}
}

typedef struct {
	bool inside;
	int nested; // an alarm within the appointment has lines of its own
	event_t ev;
	int end_day, end_minute;
	bool has_start, has_end, cancelled;
} reader_t;

static unsigned hash(const char *text) {
	unsigned h = 2166136261u;
	for (; *text; text++) {
		h = (h ^ (unsigned char)*text) * 16777619u;
	}
	return h;
}

static void keep(reader_t *r) {
	if (!r->has_start || r->cancelled) {
		return;
	}
	event_t *ev = &r->ev;
	ev->length = 1;
	if (r->has_end && r->end_day > ev->day) {
		// An end at midnight, or the end of a whole day, is the day after.
		ev->length = r->end_day - ev->day + (r->end_minute > 0 ? 1 : 0);
	}
	if (event_count == event_room) {
		int room = event_room ? event_room * 2 : 64;
		event_t *grown = realloc(events, (size_t)room * sizeof(*grown));
		if (!grown) {
			return;
		}
		events = grown;
		event_room = room;
	}
	events[event_count++] = *ev;
}

static bool line_cb(char *name, char *params, char *value, long at, void *user) {
	(void)params, (void)at;
	reader_t *r = user;
	if (strcasecmp(name, "BEGIN") == 0) {
		if (strcasecmp(value, "VEVENT") == 0) {
			memset(r, 0, sizeof(*r));
			r->inside = true;
		} else if (r->inside) {
			r->nested++;
		}
		return true;
	}
	if (strcasecmp(name, "END") == 0) {
		if (r->inside && r->nested > 0) {
			r->nested--;
		} else if (r->inside) {
			r->inside = false;
			keep(r);
		}
		return event_count < EVENTS_MAX;
	}
	if (!r->inside || r->nested) {
		return true;
	}
	event_t *ev = &r->ev;
	int minute;
	if (strcasecmp(name, "SUMMARY") == 0) {
		pimfile_unescape(value);
		snprintf(ev->title, sizeof(ev->title), "%s", value);
	} else if (strcasecmp(name, "LOCATION") == 0) {
		pimfile_unescape(value);
		snprintf(ev->place, sizeof(ev->place), "%s", value);
	} else if (strcasecmp(name, "DTSTART") == 0) {
		r->has_start = when(value, &ev->day, &ev->minute);
	} else if (strcasecmp(name, "DTEND") == 0) {
		r->has_end = when(value, &r->end_day, &r->end_minute);
	} else if (strcasecmp(name, "RRULE") == 0) {
		rule(ev, value);
	} else if (strcasecmp(name, "UID") == 0) {
		ev->uid = hash(value);
	} else if (strcasecmp(name, "RECURRENCE-ID") == 0) {
		when(value, &ev->replaces, &minute);
	} else if (strcasecmp(name, "STATUS") == 0) {
		r->cancelled = strcasecmp(value, "CANCELLED") == 0;
	} else if (strcasecmp(name, "EXDATE") == 0) {
		for (char *p = value; p && ev->skip_count < SKIPS_MAX; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL) {
			if (when(p, &ev->skips[ev->skip_count], &minute)) {
				ev->skip_count++;
			}
		}
	}
	return true;
}

static void read_cb(const char *path, void *user) {
	(void)user;
	reader_t r = {0};
	pimfile_read(path, 0, line_cb, &r);
}

void calendardb_load(const char *folder) {
	unsigned sum = pimfile_each(folder, "ics", NULL, NULL);
	if (loaded && sum == loaded_sum) {
		return;
	}
	loaded = true;
	loaded_sum = sum;
	event_count = 0;
	pimfile_each(folder, "ics", read_cb, NULL);

	// One moved out of its series leaves a gap where it was.
	for (int i = 0; i < event_count; i++) {
		for (int j = 0; events[i].replaces && j < event_count; j++) {
			event_t *series = &events[j];
			if (series->uid == events[i].uid && !series->replaces && series->skip_count < SKIPS_MAX) {
				series->skips[series->skip_count++] = events[i].replaces;
			}
		}
	}
}

int calendardb_count(void) { return event_count; }

// Whether the rule, its count aside, makes the event begin on `day`.
static bool falls_on(const event_t *ev, int day) {
	int apart = day - ev->day;
	if (apart < 0) {
		return false;
	}
	int wday = calendardb_weekday(day);
	int y, m, d, y0, m0, d0;
	switch (ev->freq) {
	case DAILY:
		return apart % ev->interval == 0 && (!ev->weekdays || ev->weekdays >> wday & 1);
	case WEEKLY: {
		unsigned days = ev->weekdays ? ev->weekdays : 1u << calendardb_weekday(ev->day);
		// Weeks are counted from the Monday of the first one.
		int monday0 = ev->day - (calendardb_weekday(ev->day) + 6) % 7, monday = day - (wday + 6) % 7;
		return (days >> wday & 1) && (monday - monday0) / 7 % ev->interval == 0;
	}
	case MONTHLY:
	case YEARLY: {
		calendardb_date(day, &y, &m, &d);
		calendardb_date(ev->day, &y0, &m0, &d0);
		int steps = ev->freq == YEARLY ? y - y0 : (y - y0) * 12 + m - m0;
		if (steps % ev->interval || (ev->freq == YEARLY && m != m0)) {
			return false;
		}
		if (!ev->weekdays) {
			return d == d0;
		}
		if (!(ev->weekdays >> wday & 1)) {
			return false;
		}
		return ev->nth == 0 || (ev->nth > 0 ? (d - 1) / 7 + 1 == ev->nth
											: (days_in(y, m) - d) / 7 + 1 == -ev->nth);
	}
	default:
		return apart == 0;
	}
}

static bool begins_on(const event_t *ev, int day) {
	if (ev->until && day > ev->until) {
		return false;
	}
	if (!falls_on(ev, day)) {
		return false;
	}
	for (int i = 0; i < ev->skip_count; i++) {
		if (ev->skips[i] == day) {
			return false;
		}
	}
	if (ev->freq != ONCE && ev->count > 0) {
		int nth = 0;
		for (int at = ev->day, seen = 0; at <= day && seen < SCAN_MAX; at++, seen++) {
			nth += falls_on(ev, at);
			if (nth > ev->count) {
				return false;
			}
		}
	}
	return true;
}

// The day's part of an event, or -2 when it is not on. A long one is on all day
// from its second day.
static int minute_on(const event_t *ev, int day) {
	for (int back = 0; back < ev->length && back < 366; back++) {
		if (begins_on(ev, day - back)) {
			return back ? -1 : ev->minute;
		}
	}
	return -2;
}

bool calendardb_busy(int day) {
	for (int i = 0; i < event_count; i++) {
		if (minute_on(&events[i], day) != -2) {
			return true;
		}
	}
	return false;
}

static int by_minute(const void *a, const void *b) {
	const calendardb_entry_t *x = a, *y = b;
	return x->minute != y->minute ? x->minute - y->minute : strcmp(x->title, y->title);
}

int calendardb_on(int day, calendardb_entry_t *out, int max) {
	int count = 0;
	for (int i = 0; i < event_count && count < max; i++) {
		int minute = minute_on(&events[i], day);
		if (minute != -2) {
			out[count].minute = minute;
			snprintf(out[count].title, sizeof(out[count].title), "%s", events[i].title);
			snprintf(out[count].place, sizeof(out[count].place), "%s", events[i].place);
			count++;
		}
	}
	qsort(out, (size_t)count, sizeof(out[0]), by_minute);
	return count;
}
