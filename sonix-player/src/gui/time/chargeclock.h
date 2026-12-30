#ifndef CHARGECLOCK_H
#define CHARGECLOCK_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"

// The clock over the whole screen: in place of the screen going dark while the
// cable is in, and whenever the power button is pressed twice. It lies on its
// side, for a player stood up with its port to the right. A touch goes to
// the lock screen, or without one to the page underneath. When it comes and goes is power.c's business
// (power_set_dock_hook).

void chargeclock_init(gui_config_t *cfg);
bool chargeclock_is_visible(void);

// Settings > Screen: whether it comes by itself. On unless switched off.
bool chargeclock_get_enabled(void);
void chargeclock_set_enabled(bool on);

#endif /* CHARGECLOCK_H */
