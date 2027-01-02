#ifndef IPODVIEW_H
#define IPODVIEW_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

#include "src/gui/shell/ipodmarks.h"

// The iPod theme's Now Playing screen, after the 4th generation iPod nano,
// whose 240x320 panel is the V1's own: a dark bar across the top, the sleeve
// square from edge to edge, and a dark panel with the title, the artist and
// the bar between its two clocks.
//
// Every number and colour in it was measured off a photograph of the original,
// its screen laid over this one's 240x320: a rim two pixels wide goes all the
// way round, the sleeve is the 236 pixels it leaves, and the panel is the
// sleeve's own reflection, going dark towards the foot.
//
// Only what surrounds the sleeve is built here. The sleeve is the player's own,
// and so is everything that happens: this file draws, and player.c decides and
// listens.
#define IPODVIEW_BAR_H 22 // the rim's top included
#define IPODVIEW_ART 236
#define IPODVIEW_PANEL_H 62 // and here its foot

typedef struct {
	lv_obj_t *bar;	  // the top bar
	lv_obj_t *panel;  // the lower panel
	lv_obj_t *edge[2]; // the rim either side of the sleeve
	lv_obj_t *words;  // what the panel says, hidden while the buttons are up
	lv_obj_t *title;
	lv_obj_t *artist;
	lv_obj_t *slider; // 0..1000, like the player's own
	lv_obj_t *row;	  // the buttons laid over the panel, hidden until asked for
	lv_obj_t *fav_btn;
	lv_obj_t *mode_btn;
	lv_obj_t *speed_btn;
	lv_obj_t *more_btn;
} ipodview_t;

// What the row of buttons shows. A NULL icon leaves its button out.
typedef struct {
	const lv_image_dsc_t *fav;
	bool starred;
	const lv_image_dsc_t *mode;
	bool mode_on;
	const char *speed;
	const lv_image_dsc_t *more;
} ipodview_buttons_t;

// Builds both pieces as children of `parent`, hidden.
void ipodview_build(ipodview_t *view, lv_obj_t *parent);

void ipodview_show(ipodview_t *view, bool on);
void ipodview_set_names(ipodview_t *view, const char *title, const char *artist);
void ipodview_set_status(ipodview_t *view, const ipodmarks_status_t *status);

// The sleeve on show, for the panel to reflect; NULL for none, and the panel
// then reflects a plain sleeve of `ground`. The picture is read here and now and
// not held on to.
void ipodview_set_cover(ipodview_t *view, const lv_image_dsc_t *cover, lv_color_t ground);

// The clocks, in seconds from the start of what the bar stands for, and the
// bar itself unless `value` is negative (a finger is on it).
void ipodview_set_progress(ipodview_t *view, double elapsed, double length, int value);

// A station has no length: the bar and the clocks go, and `note` may take
// their place. NULL or "" for none.
void ipodview_set_live(ipodview_t *view, bool live, const char *note);

void ipodview_set_buttons(ipodview_t *view, const ipodview_buttons_t *buttons);
void ipodview_show_row(ipodview_t *view, bool on);

// The faces have changed size: puts each line back on its own middle.
void ipodview_fonts_changed(ipodview_t *view);

#endif // IPODVIEW_H
