#ifndef ALARMSOUND_H
#define ALARMSOUND_H

#include <stdbool.h>
#include <stdint.h>

// The sound of the timer and the alarms: three soft bell notes, repeated.
//
// The V1 has no speaker, so this is always heard in somebody's ears. It starts
// barely audible, takes ALARMSOUND_RISE_S to reach its full level, and that
// level is a moderate one: well below the peaks of the music, and following the
// same volume.

#define ALARMSOUND_RATE 48000
#define ALARMSOUND_RISE_S 8
#define ALARMSOUND_PEAK 6144 // -14.5 dBFS

// Pauses what is playing and rings until stopped; what was playing carries on
// where it was. Both return at once and are for the UI thread.
void alarmsound_start(void);
void alarmsound_stop(void);

// Playback was started from somewhere else (the play key, say) while this rang.
// The sound has already given way to it.
bool alarmsound_interrupted(void);

// `frames` stereo frames of the sound, from `position` frames after its start.
void alarmsound_fill(int16_t *out, int frames, uint32_t position);

#endif /* ALARMSOUND_H */
