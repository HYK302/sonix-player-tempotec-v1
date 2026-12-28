#ifndef ALARMCLOCK_H
#define ALARMCLOCK_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

// The timer and the alarms of the Time page: what is set, when each is due and
// what is left. No drawing and no sound here (see gui/time and alarmsound.h).
// Everything runs on the UI thread.

#define ALARMCLOCK_MAX 5
#define ALARMCLOCK_EVERY_DAY 0x7f

typedef struct {
	bool enabled;
	int hour, minute; // local time, 0 to 23
	unsigned days;	  // bit 0 is Monday; none set rings once and switches itself off
} alarmclock_alarm_t;

typedef enum { ALARMCLOCK_NOTHING, ALARMCLOCK_TIMER, ALARMCLOCK_ALARM } alarmclock_event_t;
typedef enum { ALARMCLOCK_TIMER_IDLE, ALARMCLOCK_TIMER_RUNNING, ALARMCLOCK_TIMER_PAUSED } alarmclock_timer_state_t;

// The local date and time the alarms go by. False while the clock is not set.
bool alarmclock_now(struct tm *out);

void alarmclock_init(void); // reads the alarms back; after config and clock

int alarmclock_count(void);
bool alarmclock_get(int index, alarmclock_alarm_t *out);
int alarmclock_add(const alarmclock_alarm_t *alarm); // its index, -1 when full
void alarmclock_set(int index, const alarmclock_alarm_t *alarm);
void alarmclock_remove(int index);

// The timer. It counts suspended time, and does not survive a power-off.
void alarmclock_timer_start(uint32_t seconds);
void alarmclock_timer_pause(void);
void alarmclock_timer_resume(void);
void alarmclock_timer_cancel(void);
alarmclock_timer_state_t alarmclock_timer_state(void);
uint32_t alarmclock_timer_left(void); // seconds, rounded up
uint32_t alarmclock_timer_last(void); // the length last started, for the wheels

// What came due since the last call. An alarm also says which time it was set to.
alarmclock_event_t alarmclock_tick(int *hour, int *minute);

// Rings the alarm of `hour`:`minute` again after so many minutes.
void alarmclock_snooze(int hour, int minute, int minutes);

// Whether something is still to ring, and in how many seconds the first of it
// is due (-1: nothing). The standby and the automatic shutdown ask these.
bool alarmclock_pending(void);
long alarmclock_seconds_until_next(void);

// The next alarm, the timer left out, a snoozed one at the time it rings again:
// in how many seconds, and at what o'clock. -1 when there is none.
long alarmclock_next_alarm(int *hour, int *minute);

#endif /* ALARMCLOCK_H */
