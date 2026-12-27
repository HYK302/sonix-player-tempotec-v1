#ifndef STREAMPAGE_H
#define STREAMPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Stream, on the main menu: a short list of live stations built into the
// player. To add one, add a line to STATIONS in streampage.c.
extern lv_obj_t *stream_screen;

void streampage_init(gui_config_t *cfg);

#endif /* STREAMPAGE_H */
