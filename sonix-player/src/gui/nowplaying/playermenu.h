#ifndef PLAYERMENU_H
#define PLAYERMENU_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// The iPod's menu over Now Playing. The original brought it with the centre
// button held; here it is pulled down from under the title bar. It stands over the sleeve,
// which goes dim behind it, until something is chosen.
//
// This file draws it and moves it. What a choice does is the caller's.

typedef enum {
	PLAYERMENU_ON_THE_GO,
	PLAYERMENU_ALBUM,
	PLAYERMENU_ARTIST,
	PLAYERMENU_CANCEL,
	PLAYERMENU_COUNT
} playermenu_item_t;

// `pick` is told of every choice but Cancel. For On-The-Go it is called at once
// and answers whether the song went in, and the row blinks if it did; the other
// two are called when the menu has gone up again.
void playermenu_init(lv_obj_t *parent, int top, bool (*pick)(playermenu_item_t item));

bool playermenu_is_open(void);

// The pull: the menu follows the finger, `dy` pixels from where it went down.
void playermenu_drag_begin(void);
void playermenu_drag_update(int dy);
void playermenu_drag_end(void);

void playermenu_open(void);
void playermenu_close(bool animate);

// The keys.
void playermenu_turn(bool down);
void playermenu_select(void);

#endif // PLAYERMENU_H
