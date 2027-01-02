#ifndef GESTURES_H
#define GESTURES_H

#include <stdbool.h>

// Whether a swipe up over a page leads back to the main menu.
bool gestures_swipe_up_home(void);
void gestures_set_swipe_up_home(bool on);

#endif /* GESTURES_H */
