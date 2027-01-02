#ifndef WEATHERPAGE_H
#define WEATHERPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Weather, on the More page: the weather now and the next days for one place,
// which is looked up by name on a second page and kept in the config. Nothing
// is asked of the network unless one of the two pages is up.
extern lv_obj_t *weather_screen;
extern lv_obj_t *weathercity_screen;

void weatherpage_init(gui_config_t *cfg);

#endif /* WEATHERPAGE_H */
