#ifndef CALENDARS_H
#define CALENDARS_H

#include "src/gui/shell/gui.h"

// Extras > Calendars: a month to a page, a mark on the days that have something
// in the card's Calendars folder (see calendardb.h), and what it is on a tap.

void calendars_init(gui_config_t *cfg);
void calendars_open(void);

#endif // CALENDARS_H
