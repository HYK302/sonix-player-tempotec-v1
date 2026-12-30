#ifndef WEATHERPAGE_H
#define WEATHERPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Weather, on the More page: the weather now and the next days for one place,
// which is looked up by name on a second page and kept in the config. Nothing
// is asked of the network unless one of the two pages or the charging clock is up.
extern lv_obj_t *weather_screen;
extern lv_obj_t *weathercity_screen;

void weatherpage_init(gui_config_t *cfg);

// For the charging clock, which calls it every second while it is up: the
// temperature now in degrees Celsius and a mask of the weather, 26 px or, when
// `large`, 60. Asks for new figures when they are due. False when there is
// nothing to show: no place chosen, no answer yet, or one too old to go by.
bool weatherpage_current(int *temperature, const lv_image_dsc_t **picture, bool large);

#endif /* WEATHERPAGE_H */
