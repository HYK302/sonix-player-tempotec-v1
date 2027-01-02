#ifndef STOPWATCH_H
#define STOPWATCH_H

#include "src/gui/shell/gui.h"

// Extras > Stopwatch: it goes on running whatever page is up, and through
// standby.

extern lv_obj_t *stopwatch_screen;

void stopwatch_init(void);

#endif // STOPWATCH_H
