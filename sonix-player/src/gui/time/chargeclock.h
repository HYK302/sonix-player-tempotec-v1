#ifndef CHARGECLOCK_H
#define CHARGECLOCK_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"

// The charging clock: with the cable in, a dim analogue clock takes the place of
// the screen going dark. It lies on its side, for a player stood up with its
// port to the right. A touch goes back to the page underneath; the power button
// and pulling the cable switch the screen off. When it comes and goes is
// power.c's business (power_set_dock_hook).

void chargeclock_init(gui_config_t *cfg);
bool chargeclock_is_visible(void);

// Settings > Screen. On unless switched off.
bool chargeclock_get_enabled(void);
void chargeclock_set_enabled(bool on);

#endif /* CHARGECLOCK_H */
