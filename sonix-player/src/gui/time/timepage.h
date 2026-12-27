#ifndef TIMEPAGE_H
#define TIMEPAGE_H

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"

// Time, on the main menu: a timer and up to five alarms, and the card that
// comes up over everything when one of them rings.

extern lv_obj_t *time_screen;
extern lv_obj_t *timer_screen;
extern lv_obj_t *alarms_screen;
extern lv_obj_t *alarmedit_screen;

void timepage_init(gui_config_t *cfg);
void timepage_ring_init(gui_config_t *cfg); // after the other top-layer chrome

#endif /* TIMEPAGE_H */
