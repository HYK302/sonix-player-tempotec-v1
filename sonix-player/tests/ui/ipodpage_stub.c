// The iPod pages' fonts and frame for a test that is about what stands on the
// page: a white page with room for the title bar, and the title kept as text.

#include <stdio.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/ipodbar.h"
#include "src/gui/shell/ipodmarks.h"
#include "src/gui/shell/ipodmenu.h"

lv_font_t font_ipod_row, font_ipod_sub, font_ipod_by, font_ipod_artist;

char ipodpage_title[96];

void ipodbar_set_title(lv_obj_t *screen, const char *title) {
	(void)screen;
	snprintf(ipodpage_title, sizeof(ipodpage_title), "%s", title);
}

void ipodbar_place(lv_obj_t *label, const lv_font_t *font, int x, int base) {
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_pos(label, x, base - (lv_font_get_line_height(font) - font->base_line));
}

lv_obj_t *ipodmenu_plain_page(lv_obj_t *screen, const char *title) {
	font_ipod_row = font_ipod_sub = font_ipod_by = font_ipod_artist = lv_font_montserrat_14;
	lv_obj_t *page = lv_obj_create(screen);
	lv_obj_remove_style_all(page);
	lv_obj_set_pos(page, 0, IPODBAR_H);
	lv_obj_set_size(page, 240, 320 - IPODBAR_H);
	ipodbar_set_title(screen, title);
	return page;
}

void ipodmenu_scrollbar(lv_obj_t *obj) { (void)obj; }
void ipodmenu_draw_blue(lv_event_t *e, int w, int h, bool chevron) { (void)e; (void)w; (void)h; (void)chevron; }
bool ipodmenu_is_swipe(void) { return false; }

void ipodmarks_rect(lv_event_t *e, int x, int y, int w, int h, uint32_t rgb, lv_opa_t opa) {
	(void)e; (void)x; (void)y; (void)w; (void)h; (void)rgb; (void)opa;
}
