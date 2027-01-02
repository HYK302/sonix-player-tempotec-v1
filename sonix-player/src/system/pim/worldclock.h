#ifndef WORLDCLOCK_H
#define WORLDCLOCK_H

#include <time.h>

// The cities of the Clocks page, with their summer time worked out from each
// place's own rule.

typedef struct {
	const char *id;	  // what is kept in the settings
	const char *name; // as it is shown
	int minutes;	  // from UTC in winter
	int summer;		  // which rule: see worldclock.c
} worldclock_city_t;

int worldclock_count(void);
const worldclock_city_t *worldclock_city(int index);
int worldclock_find(const char *id); // -1 when there is none

// Minutes from UTC there at `utc`.
int worldclock_offset(const worldclock_city_t *city, time_t utc);

#endif // WORLDCLOCK_H
