// The timer and the alarms (alarmclock.c) against a clock moved by hand, and
// the level and shape of the sound they ring with (alarmsound.c).
//
// Real: both files. Fake: time, the settings and everything alarmsound.c plays
// through; no thread is started and no device is opened.

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int64_t fake_boot_ms = 5000;
static time_t fake_now;
static bool fake_clock_set = true;

static int fake_clock_gettime(clockid_t id, struct timespec *ts) {
	(void)id;
	ts->tv_sec = (time_t)(fake_boot_ms / 1000);
	ts->tv_nsec = (long)(fake_boot_ms % 1000) * 1000000L;
	return 0;
}
static time_t fake_time(time_t *out) {
	(void)out;
	return fake_now;
}

#define clock_gettime fake_clock_gettime
#define time fake_time
#include "src/system/device/alarmclock.c"
#undef time
#undef clock_gettime
#include "src/system/audio/alarmsound.c"

// ---- Fakes ----------------------------------------------------------------

static struct {
	char key[32], value[64];
} settings[16];
static int setting_count, saves;

const char *config_get(const char *section, const char *key, const char *fallback) {
	assert(!strcmp(section, "alarmclock"));
	for (int i = 0; i < setting_count; i++) {
		if (!strcmp(settings[i].key, key)) {
			return settings[i].value;
		}
	}
	return fallback;
}
void config_set(const char *section, const char *key, const char *value) {
	assert(!strcmp(section, "alarmclock"));
	int i = 0;
	while (i < setting_count && strcmp(settings[i].key, key)) {
		i++;
	}
	assert(i < 16);
	setting_count += i == setting_count;
	snprintf(settings[i].key, sizeof(settings[i].key), "%s", key);
	snprintf(settings[i].value, sizeof(settings[i].value), "%s", value);
}
long config_get_int(const char *section, const char *key, long fallback) {
	const char *text = config_get(section, key, "");
	return text[0] ? atol(text) : fallback;
}
void config_set_int(const char *section, const char *key, long value) {
	char text[32];
	snprintf(text, sizeof(text), "%ld", value);
	config_set(section, key, text);
}
bool config_save(void) {
	saves++;
	return true;
}
bool clock_is_set(void) { return fake_clock_set; }

audio_status_t audio_get_status(void) { return AUDIO_STATUS_STOPPED; }
void audio_pause(void) {}
void audio_resume(void) {}
bool audio_suspend_freeze(int timeout_ms) { return timeout_ms > 0; }
bool audio_external_begin_owned(const void *who, int rate, int channels, int bits, int buffer_ms) {
	return who && rate && channels && bits && buffer_ms;
}
int audio_external_write_owned(const void *who, const void *frames, int count) { return who && frames ? count : 0; }
void audio_external_end_owned(const void *who) { (void)who; }
void thread_be_realtime(const char *name, int priority) { assert(name && priority); }
bool radio_is_playing(void) { return false; }
bool radio_is_connecting(void) { return false; }
void radio_stop(void) {}
bool radio_resume(void) { return false; }
bool gui_post(void (*cb)(void *), void *user) {
	(void)cb;
	(void)user;
	return true;
}

// ---- Helpers --------------------------------------------------------------

static time_t local(int year, int month, int day, int hour, int minute, int second) {
	struct tm t = {.tm_year = year - 1900, .tm_mon = month - 1, .tm_mday = day, .tm_hour = hour, .tm_min = minute, .tm_sec = second, .tm_isdst = -1};
	return mktime(&t);
}

static int rang_h, rang_m;

static void pass(long seconds) {
	fake_now += seconds;
	fake_boot_ms += (int64_t)seconds * 1000;
}

// The tick as it runs awake, every second for so long; how many times it rang.
static int run(long seconds, alarmclock_event_t want) {
	int rang = 0;
	for (long i = 0; i < seconds; i++) {
		pass(1);
		alarmclock_event_t event = alarmclock_tick(&rang_h, &rang_m);
		if (event != ALARMCLOCK_NOTHING) {
			assert(event == want);
			rang++;
		}
	}
	return rang;
}

static void fresh(time_t now) {
	setting_count = 0;
	fake_now = now;
	alarmclock_init();
	assert(alarmclock_count() == 0 && !alarmclock_pending() && alarmclock_seconds_until_next() == -1);
}

// ---- Tests ----------------------------------------------------------------

static void test_timer(void) {
	fresh(local(2026, 3, 4, 12, 0, 0));
	assert(alarmclock_timer_last() == 300);
	alarmclock_timer_start(0);
	assert(alarmclock_timer_state() == ALARMCLOCK_TIMER_IDLE);

	alarmclock_timer_start(90);
	assert(alarmclock_timer_left() == 90 && alarmclock_pending() && alarmclock_seconds_until_next() == 90);
	assert(run(30, ALARMCLOCK_TIMER) == 0 && alarmclock_timer_left() == 60);
	alarmclock_timer_pause();
	assert(!alarmclock_pending()); // a paused one does not hold the player on
	assert(run(500, ALARMCLOCK_TIMER) == 0 && alarmclock_timer_left() == 60);
	alarmclock_timer_resume();
	assert(run(59, ALARMCLOCK_TIMER) == 0 && run(1, ALARMCLOCK_TIMER) == 1);
	assert(alarmclock_timer_state() == ALARMCLOCK_TIMER_IDLE && !alarmclock_pending());
	assert(alarmclock_timer_last() == 90);

	alarmclock_timer_start(90);
	alarmclock_timer_cancel();
	assert(run(200, ALARMCLOCK_TIMER) == 0);

	// Setting the clock, or not having set it, is nothing to the timer.
	fake_clock_set = false;
	alarmclock_timer_start(10);
	fake_now -= 100000;
	assert(run(9, ALARMCLOCK_TIMER) == 0 && run(1, ALARMCLOCK_TIMER) == 1);
	fake_clock_set = true;
}

static void test_alarms(void) {
	// 4 March 2026 is a Wednesday.
	fresh(local(2026, 3, 4, 6, 0, 0));
	alarmclock_alarm_t a = {.enabled = true, .hour = 7, .minute = 30};
	assert(alarmclock_add(&a) == 0);
	assert(alarmclock_seconds_until_next() == 5400);
	assert(run(5399, ALARMCLOCK_ALARM) == 0 && run(1, ALARMCLOCK_ALARM) == 1 && rang_h == 7 && rang_m == 30);
	assert(alarmclock_get(0, &a) && !a.enabled); // once: off by itself, still there
	assert(!alarmclock_pending() && run(86400, ALARMCLOCK_ALARM) == 0);

	// Snooze: five minutes, and only then.
	alarmclock_snooze(7, 30, 5);
	assert(alarmclock_seconds_until_next() == 300);
	assert(run(299, ALARMCLOCK_ALARM) == 0 && run(1, ALARMCLOCK_ALARM) == 1 && rang_h == 7 && rang_m == 30);
	assert(!alarmclock_pending());

	// Weekdays only: Thursday, Friday, then Monday.
	fresh(local(2026, 3, 4, 8, 0, 0));
	a = (alarmclock_alarm_t){.enabled = true, .hour = 7, .minute = 0, .days = 0x1f};
	alarmclock_add(&a);
	assert(alarmclock_seconds_until_next() == 23 * 3600);
	assert(run(7 * 86400, ALARMCLOCK_ALARM) == 5);
	assert(alarmclock_get(0, &a) && a.enabled);

	// Sunday, from the Sunday just after it rang: a whole week.
	fresh(local(2026, 3, 8, 7, 0, 0));
	a.days = 1u << 6;
	alarmclock_add(&a);
	assert(alarmclock_seconds_until_next() == 7 * 86400);

	// Two on the same minute ring as one, and a clock never set rings none.
	fresh(local(2026, 3, 4, 6, 59, 0));
	a = (alarmclock_alarm_t){.enabled = true, .hour = 7};
	alarmclock_add(&a);
	alarmclock_add(&a);
	assert(run(600, ALARMCLOCK_ALARM) == 1 && !alarmclock_pending());
	a.enabled = true;
	alarmclock_set(1, &a);
	fake_clock_set = false;
	assert(!alarmclock_pending() && run(2 * 86400, ALARMCLOCK_ALARM) == 0);
	fake_clock_set = true;
}

static void test_clock_jumps(void) {
	alarmclock_alarm_t a = {.enabled = true, .hour = 7, .days = ALARMCLOCK_EVERY_DAY};
	alarmclock_event_t event;

	// Asleep since the evening, woken a few seconds early by the RTC.
	fresh(local(2026, 3, 4, 22, 0, 0));
	alarmclock_add(&a);
	long due = alarmclock_seconds_until_next();
	assert(due == 9 * 3600);
	pass(due - 4);
	assert(alarmclock_tick(&rang_h, &rang_m) == ALARMCLOCK_NOTHING);
	assert(run(4, ALARMCLOCK_ALARM) == 1);

	// Woken a little late: it still rings, once.
	pass(86400 + 20);
	event = alarmclock_tick(&rang_h, &rang_m);
	assert(event == ALARMCLOCK_ALARM && run(3600, ALARMCLOCK_ALARM) == 0);

	// The clock put forward past it by hours is not it ringing late.
	fresh(local(2026, 3, 4, 6, 0, 0));
	alarmclock_add(&a);
	fake_now = local(2026, 3, 4, 9, 0, 0);
	assert(alarmclock_tick(&rang_h, &rang_m) == ALARMCLOCK_NOTHING);
	// Put back before it, it rings when the time comes again.
	fake_now = local(2026, 3, 4, 6, 59, 0);
	assert(alarmclock_tick(&rang_h, &rang_m) == ALARMCLOCK_NOTHING);
	assert(run(60, ALARMCLOCK_ALARM) == 1);
}

static void test_storage(void) {
	fresh(local(2026, 3, 4, 6, 0, 0));
	alarmclock_alarm_t a = {.enabled = true};
	for (int i = 0; i < ALARMCLOCK_MAX; i++) {
		a.hour = i + 1;
		a.days = (unsigned)i;
		assert(alarmclock_add(&a) == i);
	}
	assert(alarmclock_add(&a) == -1); // full
	alarmclock_remove(1);
	alarmclock_init();
	assert(alarmclock_count() == 4);
	assert(alarmclock_get(1, &a) && a.hour == 3 && a.days == 2 && a.enabled);
	assert(alarmclock_get(3, &a) && a.hour == 5 && !alarmclock_get(4, &a));

	a.hour = 24;
	assert(alarmclock_add(&a) == -1);
	config_set("alarmclock", "alarm0", "1 99:00 5"); // damaged by hand: dropped
	config_set("alarmclock", "alarm2", "nonsense");
	alarmclock_init();
	assert(alarmclock_count() == 2);
}

static void test_sound(void) {
	enum { SECONDS = 24, FRAMES = SECONDS * ALARMSOUND_RATE };
	int16_t *pcm = malloc(FRAMES * 2 * sizeof(int16_t));
	assert(pcm);
	for (int at = 0; at < FRAMES; at += CHUNK) {
		alarmsound_fill(pcm + at * 2, CHUNK, (uint32_t)at);
	}
	int first = 0, full = 0, step = 0;
	for (int i = 0; i < FRAMES; i++) {
		int v = abs(pcm[i * 2]);
		assert(pcm[i * 2] == pcm[i * 2 + 1]);
		if (i < 2 * ALARMSOUND_RATE && v > first) first = v;
		if (i > ALARMSOUND_RISE_S * ALARMSOUND_RATE && v > full) full = v;
		if (i && abs(pcm[i * 2] - pcm[i * 2 - 2]) > step) step = abs(pcm[i * 2] - pcm[i * 2 - 2]);
	}
	printf("sound: first two seconds peak %d, full level %d of 32767, largest step %d\n", first, full, step);
	assert(pcm[0] == 0);
	assert(first < full / 5);						// starts far quieter
	assert(full > ALARMSOUND_PEAK / 3 && full <= ALARMSOUND_PEAK); // moderate, never above the cap
	assert(step < ALARMSOUND_PEAK / 5);				// no clicks

	// The last note dies away evenly: 60 ms by 60 ms it only gets quieter, by no
	// more than a little each time, until it is next to nothing at the end.
	const int start = 4 * PATTERN + 2 * NOTE_GAP, window = 3 * CHUNK;
	int before = 0, last = 0;
	for (int at = start + 10 * CHUNK; at + window <= 5 * PATTERN; at += window) {
		int peak = 0;
		for (int i = at; i < at + window; i++) {
			peak = LV_MAX(peak, abs(pcm[i * 2]));
		}
		assert(!before || peak <= before);
		assert(before < 40 || peak > before * 6 / 10);
		before = last = peak;
	}
	assert(last < 4);

	// However it is cut up, it is the same sound.
	int16_t other[2 * 777];
	alarmsound_fill(other, 777, 4 * PATTERN + 500);
	for (int i = 0; i < 2 * 777; i++) {
		assert(abs(other[i] - pcm[2 * (4 * PATTERN + 500) + i]) <= 1);
	}
	free(pcm);
}

int main(void) {
	test_timer();
	test_alarms();
	test_clock_jumps();
	test_storage();
	test_sound();
	printf("PASS alarm clock\n");
	return 0;
}
