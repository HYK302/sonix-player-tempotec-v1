#ifndef CLOCKS_H
#define CLOCKS_H

#include "src/gui/shell/gui.h"

// Extras > Clocks: the time here and in the cities that were added, each on a
// face that is white by day and black by night.

extern lv_obj_t *clocks_screen;

void clocks_init(gui_config_t *cfg);

#endif // CLOCKS_H
