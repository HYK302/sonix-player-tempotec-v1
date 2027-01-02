#ifndef COVERFLOW_H
#define COVERFLOW_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

#include "src/gui/shell/gui.h"

// Cover Flow as on the iPod nano: the player lies on its side with its port to
// the right, and the albums stand in a row, by artist and then by name, with
// whatever does not begin with a letter after Z. The one in the middle faces the
// user; chosen, it turns over and has its songs on its back.
//
// It opens on the album that is playing, out of Now Playing by turning that
// page's picture into the row, and on the first album of all when none is.
//
// A sheet over everything else, not a page: closing it leaves what was there.

void coverflow_init(gui_config_t *cfg);

// True from the moment it comes up until it has gone again.
bool coverflow_is_open(void);

// Brings it up. False when it cannot come: no card, no albums, or something else
// has the screen to itself.
bool coverflow_show(void);

// The same for the pull from the edge, which has a switch of its own.
void coverflow_open(void);

void coverflow_close(bool animate);

// Two quick presses of the power button. On a lit screen they open it and close
// it again; on a dark one they light the screen with it already there.
bool coverflow_double_press(bool from_dark);

// The keys: the next or the previous album, or song on the back of one; the
// album turned over, or the song played; and back, from the songs to the covers
// and from those to the page underneath.
void coverflow_turn(bool down);
void coverflow_select(void);
void coverflow_back(void);

// Whether a pull from the edge opens it. Off by default; the menu and the power
// button do not ask.
bool coverflow_enabled(void);
void coverflow_set_enabled(bool on);

// That pull. begin() says no when it cannot open at all; end() opens it when the
// finger has gone far enough, either way.
bool coverflow_drag_begin(void);
void coverflow_drag_update(int dy);
void coverflow_drag_end(void);

// Puts the pull on a target of the main menu: up from the bottom of the screen.
// With the stock gestures chosen it refuses, and comes from the top bar instead.
void coverflow_attach_edge(lv_obj_t *target, gui_config_t *cfg);

// True while that pull is followed and for one tick afterwards: the target it
// began on still gets its CLICKED, and has to ask.
bool coverflow_drag_active(void);

#endif /* COVERFLOW_H */
