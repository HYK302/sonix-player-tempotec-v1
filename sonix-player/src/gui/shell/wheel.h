#ifndef WHEEL_H
#define WHEEL_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// The click wheel, out of the keys on the side.
//
// One row of the page on show is the chosen one and is drawn with the iPod's
// blue bar. Previous and next move the choice, Play presses it, and Play held
// goes back. It works on whatever page or card is on top without the page
// knowing: what can be chosen is whatever there takes a tap.
//
// A page that is exempt keeps the keys for skipping, and every call then answers
// false for the caller to carry on with: the player, a game, a book, the
// screensaver.

// The iPod's blue, top to bottom, and the state a chosen object carries.
#define WHEEL_BLUE_TOP 0x14a5cd
#define WHEEL_BLUE_FOOT 0x1a64a8
#define WHEEL_CHOSEN LV_STATE_USER_1

void wheel_init(void);

// A page or a card that wants nothing of it. NULL is ignored.
void wheel_exempt(lv_obj_t *root);

// One click of the wheel, down the page or up it.
bool wheel_turn(bool down);
bool wheel_select(void);

// Closes the card on top, if there is one and it closes by a tap beside it.
// False when there is none, and going back is the page's business.
bool wheel_dismiss(void);

// A page has come up: chooses its first row, or, returned to, the row that was
// chosen when it was left. For switcher_set_page_hook().
void wheel_page_shown(lv_obj_t *screen, bool forward);

// What lay over the page has gone without the page being told.
void wheel_refresh(void);

// The page just opened begins on `obj` and not on its first row. `obj` has to
// outlive the page's coming up.
void wheel_start_at(lv_obj_t *screen, lv_obj_t *obj);

// The object chosen now, or NULL.
lv_obj_t *wheel_chosen(void);

#endif // WHEEL_H
