#ifndef IPODMENU_H
#define IPODMENU_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"

// A menu as the iPod nano drew one: the title bar, then ten white rows to a
// screen, black names, a blue bar on the chosen one, and down the right edge a
// plain square-ended scrollbar once there are more rows than fit.

typedef struct {
	const char *label; // a tag in the language table
	void (*action)(void);
	lv_obj_t **page;			   // or the page to go to
	lv_obj_t *(*page_of)(void);	   // or what answers with it
	const char *(*value)(void);	   // shown at the right, and then there is no chevron
	bool (*shown)(void);		   // asked each time the menu comes up; NULL: always
	bool at_once;				   // does something rather than leading somewhere
} ipodmenu_item_t;

typedef struct ipodmenu ipodmenu_t;

// Makes `screen` a menu. `title` is a tag.
ipodmenu_t *ipodmenu_build(lv_obj_t *screen, const char *title);
void ipodmenu_set_title(ipodmenu_t *menu, const char *text); // the text itself

// Rows the program knows beforehand. `items` has to stay where it is.
void ipodmenu_add_items(ipodmenu_t *menu, const ipodmenu_item_t *items, int count);

// Rows with the user's own words, `value` NULL or at the right. `pick` is given
// the number the row was added with; NULL makes a row that only says something.
void ipodmenu_add_text(ipodmenu_t *menu, const char *text, const char *value, void (*pick)(int id), int id);

// Takes every row away.
void ipodmenu_clear(ipodmenu_t *menu);

// A sentence in the middle of a menu with no rows. NULL takes it away.
void ipodmenu_set_note(ipodmenu_t *menu, const char *text);

// Keeps `height` pixels under the title bar free of rows, and answers with them.
lv_obj_t *ipodmenu_head(ipodmenu_t *menu, int height);

// Reads the values and what is shown again. Done by itself as the menu comes up
// and after a row was chosen.
void ipodmenu_refresh(ipodmenu_t *menu);

// The blue bar, `w` by `h` from the top left corner of what is being drawn.
void ipodmenu_draw_blue(lv_event_t *e, int w, int h, bool chevron);

// What a page of its own looks like: white, under an iPod title bar. Answers
// with everything below the bar. `title` is a tag.
lv_obj_t *ipodmenu_plain_page(lv_obj_t *screen, const char *title);

// The iPod's scrollbar on something that scrolls.
void ipodmenu_scrollbar(lv_obj_t *obj);

// A swipe across the row, and not a tap on it.
bool ipodmenu_is_swipe(void);

#endif // IPODMENU_H
