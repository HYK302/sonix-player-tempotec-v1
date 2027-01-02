#ifndef IPODHOME_H
#define IPODHOME_H

#include "src/gui/shell/gui.h"

// The home screen of the fixed iPod look: the original's first menu, black on
// white under its pale title bar, with the blue bar on the chosen row. It takes
// the place of the tiled main menu on the same screen object.
//
// The original cut its menu short for a strip of moving covers underneath; that
// strip is not here, and the white goes down to the foot of the screen.
void ipodhome_init(gui_config_t *cfg);

#endif // IPODHOME_H
