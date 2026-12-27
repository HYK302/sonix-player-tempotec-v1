#include "alarmsound.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "audio.h"
#include "src/gui/shell/gui.h"
#include "src/system/streaming/radio.h"

#define CHUNK (ALARMSOUND_RATE / 50) // 20 ms
#define BUFFER_MS 200
#define FADE_CHUNKS 12
#define START_LEVEL 0.06f // of the full level, -24 dB

// Three notes going up, C5 E5 G5, then a rest.
#define NOTES 3
#define NOTE_GAP (ALARMSOUND_RATE * 24 / 100)
#define PATTERN (ALARMSOUND_RATE * 26 / 10)
#define ATTACK (ALARMSOUND_RATE * 15 / 1000)
#define NOTE_LEVEL 0.50f
static const float note_hz[NOTES] = {523.25f, 659.26f, 783.99f};

static float note(float hz, int32_t frame) {
	float t = (float)frame / ALARMSOUND_RATE;
	float env = expf(-t / 0.38f);
	if (frame < ATTACK) {
		float x = (float)frame / ATTACK;
		env *= x * x * (3 - 2 * x);
	}
	// The rest of the pattern is long enough for the last note to be inaudible
	// by its end, but not zero: take it there, or it would click.
	int32_t left = PATTERN - NOTE_GAP * (NOTES - 1) - frame;
	if (left < ALARMSOUND_RATE / 4) {
		env *= (float)left / (ALARMSOUND_RATE / 4);
	}
	float phase = 6.2831853f * hz * t;
	return env * (0.88f * sinf(phase) + 0.12f * sinf(2 * phase));
}

void alarmsound_fill(int16_t *out, int frames, uint32_t position) {
	for (int i = 0; i < frames; i++) {
		uint32_t at = position + (uint32_t)i;
		float rise = (float)at / (ALARMSOUND_RATE * ALARMSOUND_RISE_S);
		float level = rise >= 1 ? 1 : powf(START_LEVEL, 1 - rise);
		int32_t local = (int32_t)(at % PATTERN);
		float sum = 0;
		for (int n = 0; n < NOTES; n++) {
			int32_t frame = local - n * NOTE_GAP;
			if (frame >= 0 && frame < PATTERN - NOTE_GAP * (NOTES - 1)) {
				sum += note(note_hz[n], frame);
			}
		}
		int16_t value = (int16_t)(sum * NOTE_LEVEL * level * ALARMSOUND_PEAK);
		out[2 * i] = out[2 * i + 1] = value;
	}
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static bool wanted; // under lock
static bool alive;	// the worker exists; under lock
static atomic_bool interrupted;
static const char owner = 0; // its address holds the output

// UI thread only: what to put back once the sound is over.
static bool resume_music, resume_radio;

static bool still_wanted(void) {
	pthread_mutex_lock(&lock);
	bool on = wanted;
	pthread_mutex_unlock(&lock);
	return on;
}

static void put_back(void *unused) {
	(void)unused;
	if (still_wanted()) {
		return; // ringing again already: this belongs to the end of that
	}
	bool taken = atomic_load(&interrupted);
	if (resume_radio && !taken) {
		radio_resume();
	} else if (resume_music && !taken && audio_get_status() == AUDIO_STATUS_PAUSED) {
		audio_resume();
	}
	resume_music = resume_radio = false;
}

static void ring(void) {
	int16_t pcm[CHUNK * 2];
	bool open = false;
	uint32_t position = 0;
	int fade = 0;

	// The paused track lets go of the output here, and a fresh start at the same
	// position is what its resume becomes.
	bool frozen = audio_suspend_freeze(3000);

	while (still_wanted() || (open && fade < FADE_CHUNKS)) {
		if (audio_get_status() == AUDIO_STATUS_PLAYING) {
			atomic_store(&interrupted, true);
			break;
		}
		if (!open) {
			// Somebody else may hold it (a USB DAC session, a game, the radio on
			// its way out): keep asking, the card on the screen is up anyway.
			open = frozen && audio_external_begin_owned(&owner, ALARMSOUND_RATE, 2, 16, BUFFER_MS);
			if (!open) {
				usleep(250 * 1000);
				frozen = frozen || audio_suspend_freeze(1000);
				continue;
			}
		}
		alarmsound_fill(pcm, CHUNK, position);
		position += CHUNK;
		if (!still_wanted()) {
			for (int i = 0; i < CHUNK * 2; i++) {
				pcm[i] = (int16_t)(pcm[i] * (FADE_CHUNKS * CHUNK - fade * CHUNK - i / 2) / (FADE_CHUNKS * CHUNK));
			}
			fade++;
		}
		if (audio_external_write_owned(&owner, pcm, CHUNK) <= 0) {
			usleep(20 * 1000);
		}
	}
	if (open) {
		if (!atomic_load(&interrupted)) {
			// Closing drops what is queued: queue silence until the fade is out.
			memset(pcm, 0, sizeof(pcm));
			for (int ms = 0; ms < BUFFER_MS + 40; ms += 20) {
				audio_external_write_owned(&owner, pcm, CHUNK);
			}
		}
		audio_external_end_owned(&owner);
	}
}

static void *worker(void *unused) {
	(void)unused;
	for (;;) {
		ring();
		while (!gui_post(put_back, NULL)) {
			usleep(20 * 1000);
		}
		pthread_mutex_lock(&lock);
		if (atomic_load(&interrupted)) {
			wanted = false;
		}
		if (!wanted) {
			alive = false;
			pthread_mutex_unlock(&lock);
			return NULL;
		}
		pthread_mutex_unlock(&lock);
	}
}

void alarmsound_start(void) {
	atomic_store(&interrupted, false);
	if (radio_is_playing() || radio_is_connecting()) {
		resume_radio = true;
		radio_stop();
	}
	if (audio_get_status() == AUDIO_STATUS_PLAYING) {
		resume_music = true;
		audio_pause();
	}
	pthread_mutex_lock(&lock);
	wanted = true;
	if (!alive) {
		pthread_t thread;
		alive = pthread_create(&thread, NULL, worker, NULL) == 0;
		if (alive) {
			pthread_detach(thread);
		} else {
			fprintf(stderr, "alarmsound: no thread to ring on\n");
			wanted = false;
		}
	}
	bool failed = !wanted;
	pthread_mutex_unlock(&lock);
	if (failed) {
		put_back(NULL);
	}
}

void alarmsound_stop(void) {
	pthread_mutex_lock(&lock);
	wanted = false;
	pthread_mutex_unlock(&lock);
}

bool alarmsound_interrupted(void) { return atomic_load(&interrupted); }
