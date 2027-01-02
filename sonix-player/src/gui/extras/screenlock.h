#ifndef SCREENLOCK_H
#define SCREENLOCK_H

#include "src/gui/shell/gui.h"

// Extras > Screen Lock: four digits between whoever picks the player up and its
// pages. Once locked it stays so, switched off or not, until they are given; the
// music, and the keys that move it, go on meanwhile.
//
// Forgotten, a file called unlock.txt on the card takes it off.

void screenlock_init(gui_config_t *cfg);
void screenlock_open(void); // from Extras: the menu, or without a code yet, choosing one

bool screenlock_is_up(void);
// The wheel and the middle button, while it is up.
void screenlock_turn(bool down);
void screenlock_select(void);
// Back to the digit before; from the first, away again unless it is locked.
void screenlock_back(void);

#endif // SCREENLOCK_H
