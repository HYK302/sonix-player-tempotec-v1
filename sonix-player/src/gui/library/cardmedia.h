#ifndef CARDMEDIA_H
#define CARDMEDIA_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Videos and Photos: what is in the card's folders of those names, and in the
// folders inside them, as one list by name.
//
// Folders of their own rather than the whole card, as the original kept them:
// every album on the card brings a cover picture with it, and a page of photos
// that shows five hundred of those is a page of nothing.

typedef enum {
	CARDMEDIA_VIDEOS,
	CARDMEDIA_PHOTOS,
} cardmedia_kind_t;

extern lv_obj_t *cardmedia_screen;

void cardmedia_init(gui_config_t *cfg);

// Reads the folders and shows the page.
void cardmedia_open(cardmedia_kind_t kind);

#endif // CARDMEDIA_H
