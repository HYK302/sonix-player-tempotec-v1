#ifndef IPODBAR_INCLUDED
#define IPODBAR_INCLUDED

#include "lvgl/lvgl.h"

// The iPod's title bar, which stands where the status bar does on the pages that
// ask for it: the page's name at the left, then the radios, and play or pause
// and the battery at the right. There is one, and the page that is up has it.
// Pulled down it is still the status bar; tapped, it goes back.

#define IPODBAR_HOME_H 18 // the main menu's
#define IPODBAR_H 20	  // every other page's

// `title` is the text itself. The main menu passes `home`.
void ipodbar_attach(lv_obj_t *screen, const char *title, bool home);
void ipodbar_set_title(lv_obj_t *screen, const char *title);

// One text, its baseline `base` pixels under the top of what it is on.
void ipodbar_place(lv_obj_t *label, const lv_font_t *font, int x, int base);

#endif // IPODBAR_INCLUDED
