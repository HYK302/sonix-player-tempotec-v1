#ifndef LISTMARKS_H
#define LISTMARKS_H

#include "lvgl/lvgl.h"

// The two pictures an iPod list draws itself, measured off a film of one.

// The dark square with the two sheets and the note, 50 by 50, from the top left
// corner of what is being drawn: the row that stands for every song there is.
#define LISTMARKS_ALL_SIDE 50
void listmarks_all_songs(lv_event_t *e);

// The speaker beside the song that is on, 17 by 12 at `x`, `y`.
#define LISTMARKS_SPEAKER_W 17
#define LISTMARKS_SPEAKER_H 12
void listmarks_speaker(lv_event_t *e, int x, int y, uint32_t rgb);

#endif // LISTMARKS_H
