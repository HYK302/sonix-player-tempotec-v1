#ifndef CARDMEDIA_H
#define CARDMEDIA_H

#include "src/gui/shell/gui.h"

// The films and the pictures in the card's folders for them: one flat list by
// name of everything inside, tapped to open. What is in no such folder is for
// the file manager.

typedef enum {
	CARDMEDIA_MOVIES,
	CARDMEDIA_RENTALS,
	CARDMEDIA_TV_SHOWS,
	CARDMEDIA_MUSIC_VIDEOS,
	CARDMEDIA_VIDEO_PLAYLISTS, // the .m3u files there, each opening its own list
	CARDMEDIA_PHOTOS,
} cardmedia_kind_t;

void cardmedia_init(gui_config_t *cfg);
void cardmedia_open(cardmedia_kind_t kind);

#endif // CARDMEDIA_H
