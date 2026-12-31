#ifndef STREAMPAGE_H
#define STREAMPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Stream, on the main menu: live stations built into the player, a page of genres
// and behind each its stations. To add one, add a line to STATIONS in streampage.c.
extern lv_obj_t *stream_screen;
extern lv_obj_t *streamgenre_screen;

void streampage_init(gui_config_t *cfg);

#endif /* STREAMPAGE_H */
