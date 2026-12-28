#include "alarmclock.h"

#include <stdio.h>
#include <string.h>

#include "src/system/core/config.h"
#include "src/system/device/clock.h"

#define SECTION "alarmclock"
#define DEFAULT_TIMER_S 300

// How far back an alarm that has just gone by still rings. The tick is twice a
// second, but a ringing one holds the next back for a minute, and the wall clock
// jumps forward over a suspend.
#define LATE_S 90

static alarmclock_alarm_t alarms[ALARMCLOCK_MAX];
static int alarm_count;

static alarmclock_timer_state_t timer_state;
static int64_t timer_due_ms;  // while running
static int64_t timer_left_ms; // while paused

static int64_t snooze_due_ms; // 0: none
static int snooze_hour, snooze_minute;

static time_t checked; // alarms up to this moment have been dealt with

// CLOCK_BOOTTIME: it goes on counting while the SoC is suspended, and setting
// the clock does not move it.
static int64_t boot_ms(void) {
	struct timespec ts;
#ifdef CLOCK_BOOTTIME
	if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0)
#endif
		clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

bool alarmclock_now(struct tm *out) {
	time_t now = time(NULL);
	return clock_is_set() && localtime_r(&now, out);
}

static bool valid(const alarmclock_alarm_t *a) {
	return a->hour >= 0 && a->hour < 24 && a->minute >= 0 && a->minute < 60 && a->days <= ALARMCLOCK_EVERY_DAY;
}

// The first moment after `after` this alarm is due, enabled or not.
static time_t next_at(const alarmclock_alarm_t *a, time_t after) {
	struct tm today;
	localtime_r(&after, &today);
	for (int day = 0; day <= 8; day++) {
		struct tm t = today;
		t.tm_mday += day;
		t.tm_hour = a->hour;
		t.tm_min = a->minute;
		t.tm_sec = 0;
		t.tm_isdst = -1;
		time_t at = mktime(&t); // also puts the weekday of that date in t
		if (at != (time_t)-1 && at > after && (!a->days || (a->days >> ((t.tm_wday + 6) % 7) & 1))) {
			return at;
		}
	}
	return (time_t)-1;
}

static void store(void) {
	for (int i = 0; i < ALARMCLOCK_MAX; i++) {
		char key[16], value[32] = "";
		snprintf(key, sizeof(key), "alarm%d", i);
		if (i < alarm_count) {
			snprintf(value, sizeof(value), "%d %02d:%02d %u", alarms[i].enabled, alarms[i].hour, alarms[i].minute,
					 alarms[i].days);
		} else if (!config_get(SECTION, key, "")[0]) {
			continue; // never written: leave no empty line behind
		}
		config_set(SECTION, key, value);
	}
	config_save();
}

void alarmclock_init(void) {
	alarm_count = 0;
	timer_state = ALARMCLOCK_TIMER_IDLE;
	snooze_due_ms = 0;
	checked = time(NULL);
	for (int i = 0; i < ALARMCLOCK_MAX; i++) {
		char key[16];
		int enabled;
		alarmclock_alarm_t a = {0};
		snprintf(key, sizeof(key), "alarm%d", i);
		if (sscanf(config_get(SECTION, key, ""), "%d %d:%d %u", &enabled, &a.hour, &a.minute, &a.days) == 4 && valid(&a)) {
			a.enabled = enabled != 0;
			alarms[alarm_count++] = a;
		}
	}
}

int alarmclock_count(void) { return alarm_count; }

bool alarmclock_get(int index, alarmclock_alarm_t *out) {
	if (index < 0 || index >= alarm_count) {
		return false;
	}
	*out = alarms[index];
	return true;
}

int alarmclock_add(const alarmclock_alarm_t *alarm) {
	if (alarm_count >= ALARMCLOCK_MAX || !valid(alarm)) {
		return -1;
	}
	alarms[alarm_count++] = *alarm;
	store();
	return alarm_count - 1;
}

void alarmclock_set(int index, const alarmclock_alarm_t *alarm) {
	if (index >= 0 && index < alarm_count && valid(alarm)) {
		alarms[index] = *alarm;
		store();
	}
}

void alarmclock_remove(int index) {
	if (index >= 0 && index < alarm_count) {
		alarm_count--;
		memmove(&alarms[index], &alarms[index + 1], (size_t)(alarm_count - index) * sizeof(alarms[0]));
		store();
	}
}

void alarmclock_timer_start(uint32_t seconds) {
	if (!seconds) {
		return;
	}
	timer_due_ms = boot_ms() + (int64_t)seconds * 1000;
	timer_state = ALARMCLOCK_TIMER_RUNNING;
	if (seconds != alarmclock_timer_last()) {
		config_set_int(SECTION, "timer_s", (long)seconds);
		config_save();
	}
}

void alarmclock_timer_pause(void) {
	if (timer_state == ALARMCLOCK_TIMER_RUNNING) {
		timer_left_ms = timer_due_ms - boot_ms();
		if (timer_left_ms < 1) {
			timer_left_ms = 1;
		}
		timer_state = ALARMCLOCK_TIMER_PAUSED;
	}
}

void alarmclock_timer_resume(void) {
	if (timer_state == ALARMCLOCK_TIMER_PAUSED) {
		timer_due_ms = boot_ms() + timer_left_ms;
		timer_state = ALARMCLOCK_TIMER_RUNNING;
	}
}

void alarmclock_timer_cancel(void) { timer_state = ALARMCLOCK_TIMER_IDLE; }
alarmclock_timer_state_t alarmclock_timer_state(void) { return timer_state; }

uint32_t alarmclock_timer_left(void) {
	int64_t left = timer_state == ALARMCLOCK_TIMER_RUNNING  ? timer_due_ms - boot_ms()
				   : timer_state == ALARMCLOCK_TIMER_PAUSED ? timer_left_ms
															: 0;
	return left > 0 ? (uint32_t)((left + 999) / 1000) : 0;
}

uint32_t alarmclock_timer_last(void) {
	long s = config_get_int(SECTION, "timer_s", DEFAULT_TIMER_S);
	return s > 0 && s < 24 * 3600 ? (uint32_t)s : DEFAULT_TIMER_S;
}

void alarmclock_snooze(int hour, int minute, int minutes) {
	snooze_hour = hour;
	snooze_minute = minute;
	snooze_due_ms = boot_ms() + (int64_t)minutes * 60000;
}

alarmclock_event_t alarmclock_tick(int *hour, int *minute) {
	int64_t ms = boot_ms();
	if (timer_state == ALARMCLOCK_TIMER_RUNNING && ms >= timer_due_ms) {
		timer_state = ALARMCLOCK_TIMER_IDLE;
		return ALARMCLOCK_TIMER;
	}

	time_t now = time(NULL);
	time_t from = checked;
	checked = now;
	if (from > now) {
		from = now; // the clock was put back
	} else if (now - from > LATE_S) {
		from = now - LATE_S; // put forward, or a long sleep: only what is just past
	}

	alarmclock_event_t event = ALARMCLOCK_NOTHING;
	bool changed = false;
	if (clock_is_set()) {
		// All of them: two set to the same minute ring as one.
		for (int i = 0; i < alarm_count; i++) {
			time_t at = alarms[i].enabled ? next_at(&alarms[i], from) : (time_t)-1;
			if (at == (time_t)-1 || at > now) {
				continue;
			}
			event = ALARMCLOCK_ALARM;
			*hour = alarms[i].hour;
			*minute = alarms[i].minute;
			if (!alarms[i].days) {
				alarms[i].enabled = false;
				changed = true;
			}
		}
	}
	if (changed) {
		store();
	}
	if (event != ALARMCLOCK_NOTHING) {
		return event;
	}

	if (snooze_due_ms && ms >= snooze_due_ms) {
		snooze_due_ms = 0;
		*hour = snooze_hour;
		*minute = snooze_minute;
		return ALARMCLOCK_ALARM;
	}
	return ALARMCLOCK_NOTHING;
}

long alarmclock_seconds_until_next(void) {
	int64_t best = -1;
	int64_t ms = boot_ms();
	if (timer_state == ALARMCLOCK_TIMER_RUNNING) {
		best = timer_due_ms > ms ? timer_due_ms - ms : 0;
	}
	if (snooze_due_ms) {
		int64_t left = snooze_due_ms > ms ? snooze_due_ms - ms : 0;
		best = best < 0 || left < best ? left : best;
	}
	if (clock_is_set()) {
		time_t now = time(NULL);
		for (int i = 0; i < alarm_count; i++) {
			time_t at = alarms[i].enabled ? next_at(&alarms[i], now) : (time_t)-1;
			if (at != (time_t)-1) {
				int64_t left = (int64_t)(at - now) * 1000;
				best = best < 0 || left < best ? left : best;
			}
		}
	}
	return best < 0 ? -1 : (long)(best / 1000);
}

long alarmclock_next_alarm(int *hour, int *minute) {
	if (!clock_is_set()) {
		return -1;
	}
	time_t now = time(NULL), best = (time_t)-1;
	if (snooze_due_ms) {
		int64_t left = snooze_due_ms - boot_ms();
		best = now + (time_t)(left > 0 ? left / 1000 : 0);
	}
	for (int i = 0; i < alarm_count; i++) {
		time_t at = alarms[i].enabled ? next_at(&alarms[i], now) : (time_t)-1;
		if (at != (time_t)-1 && (best == (time_t)-1 || at < best)) {
			best = at;
		}
	}
	struct tm t;
	if (best == (time_t)-1 || !localtime_r(&best, &t)) {
		return -1;
	}
	*hour = t.tm_hour;
	*minute = t.tm_min;
	return (long)(best - now);
}

bool alarmclock_pending(void) { return alarmclock_seconds_until_next() >= 0; }
