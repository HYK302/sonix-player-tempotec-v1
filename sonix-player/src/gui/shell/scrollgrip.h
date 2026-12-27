#ifndef SCROLLGRIP_H
#define SCROLLGRIP_H

#include "lvgl/lvgl.h"

// Every scrollbar can be taken hold of: a press on a page's right edge that
// then moves up or down, or stays put for a moment, drags the scrollbar, and
// the page follows in proportion instead of a finger's length at a time.
//
// It listens to the pointer rather than to the pages, so a page needs nothing
// of its own. The lists with an A-Z or year strip keep theirs: that lies over
// the scrollbar and is pressed first.
void scrollgrip_attach(lv_indev_t *indev);

#endif /* SCROLLGRIP_H */
