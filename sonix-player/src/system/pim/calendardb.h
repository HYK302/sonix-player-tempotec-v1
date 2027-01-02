#ifndef CALENDARDB_H
#define CALENDARDB_H

#include <stdbool.h>

// The appointments in the card's Calendars folder, out of the .ics files any
// calendar program exports. Read whole into memory and never written.

typedef struct {
	char title[96];
	char place[64];
	int minute; // from midnight, or -1 for the whole day
} calendardb_entry_t;

// Days are counted from the first of January 1970.
int calendardb_day(int year, int month, int day);
void calendardb_date(int day, int *year, int *month, int *dom);
int calendardb_weekday(int day); // 0 is Sunday

// Reads the folder again if anything in it has changed.
void calendardb_load(const char *folder);
int calendardb_count(void);

bool calendardb_busy(int day);

// What is on that day, in order of the clock. Returns how many were written.
int calendardb_on(int day, calendardb_entry_t *out, int max);

#endif // CALENDARDB_H
