#include "playermenu.h"

#include <stddef.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/ipodbar.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/gui/shell/wheel.h"
#include "src/system/core/lang.h"

// Measured off a film of the original, its screen laid over this 240x320.
#define ROW_H 30
#define MENU_H (ROW_H * PLAYERMENU_COUNT)
#define TEXT_BASE 21
#define GROUND_TOP 0x3a404c
#define GROUND_FOOT 0x1c2428
#define GROUND_OPA 225
#define DIM_OPA 128 // over the sleeve, with the menu all the way down
#define SLIDE_MS 250
#define BLINK_MS 70
#define BLINKS 4 // off, on, off, on

#define OPEN_PX 24 // a pull this long stays when it is let go
#define SWIPE_PX 12

static const char *const LABELS[PLAYERMENU_COUNT] = {"on_the_go_add", "browse_album", "browse_artist", "cancel"};

static lv_obj_t *veil;	// all that is under the title bar; the menu is cut off at its top
static lv_obj_t *sheet; // the menu, MENU_H high, at 0 when it is down
static lv_obj_t *rows[PLAYERMENU_COUNT];
static bool (*on_pick)(playermenu_item_t item);
static int chosen;
static bool is_open;
static int pulled;
static int waiting = -1; // what is done once the menu has gone
static lv_timer_t *blinker;
static int blinks;

static void put(void *unused, int32_t y) {
	(void)unused;
	lv_obj_set_y(sheet, y);
	lv_obj_set_style_bg_opa(veil, (lv_opa_t)(DIM_OPA * (MENU_H + y) / MENU_H), 0);
}

static void choose(int row) {
	chosen = row;
	for (int i = 0; i < PLAYERMENU_COUNT; i++) {
		lv_obj_set_state(rows[i], WHEEL_CHOSEN, i == row);
	}
}

static void gone(void) {
	lv_anim_delete(sheet, put);
	lv_obj_set_hidden(veil, true);
	int item = waiting;
	waiting = -1;
	if (item >= 0) {
		on_pick((playermenu_item_t)item);
	}
}

static void gone_cb(lv_anim_t *a) {
	(void)a;
	gone();
}

static void slide(bool down) {
	int from = lv_obj_get_style_y(sheet, 0), to = down ? 0 : -MENU_H;
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, sheet);
	lv_anim_set_exec_cb(&a, put);
	lv_anim_set_values(&a, from, to);
	lv_anim_set_duration(&a, LV_MAX(1, SLIDE_MS * LV_ABS(to - from) / MENU_H));
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	if (!down) {
		lv_anim_set_completed_cb(&a, gone_cb);
	}
	lv_anim_start(&a);
}

static void blink_stop(void) {
	if (blinker) {
		lv_timer_delete(blinker);
		blinker = NULL;
	}
}

bool playermenu_is_open(void) { return is_open; }

void playermenu_close(bool animate) {
	if (!veil || lv_obj_is_hidden(veil)) {
		return;
	}
	is_open = false;
	blink_stop();
	if (animate) {
		slide(false);
	} else {
		waiting = -1;
		gone();
	}
}

void playermenu_drag_begin(void) {
	if (!veil) {
		return;
	}
	lv_anim_delete(sheet, put);
	blink_stop();
	waiting = -1;
	pulled = 0;
	choose(PLAYERMENU_ON_THE_GO);
	put(NULL, -MENU_H);
	lv_obj_set_hidden(veil, false);
	lv_obj_move_foreground(veil);
}

void playermenu_drag_update(int dy) {
	if (!veil) {
		return;
	}
	pulled = dy;
	put(NULL, LV_CLAMP(0, dy, MENU_H) - MENU_H);
}

void playermenu_drag_end(void) {
	if (!veil) {
		return;
	}
	is_open = pulled >= OPEN_PX;
	slide(is_open);
}

void playermenu_open(void) {
	playermenu_drag_begin();
	pulled = OPEN_PX;
	playermenu_drag_end();
}

static void blink_cb(lv_timer_t *timer) {
	(void)timer;
	blinks++;
	lv_obj_set_state(rows[PLAYERMENU_ON_THE_GO], WHEEL_CHOSEN, blinks % 2 == 0);
	if (blinks >= BLINKS) {
		blink_stop();
		playermenu_close(true);
	}
}

void playermenu_select(void) {
	if (!is_open || blinker) {
		return;
	}
	if (chosen == PLAYERMENU_ON_THE_GO) {
		if (!on_pick(PLAYERMENU_ON_THE_GO)) {
			playermenu_close(true);
			return;
		}
		blinks = 0;
		blinker = lv_timer_create(blink_cb, BLINK_MS, NULL);
		return;
	}
	waiting = chosen == PLAYERMENU_CANCEL ? -1 : chosen;
	playermenu_close(true);
}

void playermenu_turn(bool down) {
	int row = chosen + (down ? 1 : -1);
	if (is_open && !blinker && row >= 0 && row < PLAYERMENU_COUNT) {
		choose(row);
	}
}

static void row_draw_cb(lv_event_t *e) {
	lv_obj_t *row = lv_event_get_target_obj(e);
	if (lv_obj_has_state(row, WHEEL_CHOSEN)) {
		ipodmenu_draw_blue(e, lv_obj_get_width(row), ROW_H, false);
	}
}

// A finger on it: a tap on a row is that row, a tap beside them puts it away, and
// so does a push back up, which it follows.
static void touch_cb(lv_event_t *e) {
	static lv_point_t start;
	static bool pushing;
	lv_indev_t *indev = lv_indev_active();
	if (!indev || !is_open || blinker) {
		return;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);
	lv_area_t a;
	lv_obj_get_coords(veil, &a);
	int row = start.y < a.y1 ? PLAYERMENU_COUNT : (start.y - a.y1) / ROW_H;
	int dy = p.y - start.y;
	switch (lv_event_get_code(e)) {
	case LV_EVENT_PRESSED:
		start = p;
		pushing = false;
		row = (p.y - a.y1) / ROW_H;
		if (row < PLAYERMENU_COUNT) {
			choose(row);
		}
		break;
	case LV_EVENT_PRESSING:
		pushing = pushing || dy < -SWIPE_PX;
		if (pushing) {
			lv_anim_delete(sheet, put);
			put(NULL, LV_CLAMP(-MENU_H, dy, 0));
		}
		break;
	case LV_EVENT_RELEASED:
		if (pushing) {
			is_open = dy > -OPEN_PX;
			slide(is_open);
		} else if (LV_ABS(dy) < SWIPE_PX && LV_ABS(p.x - start.x) < SWIPE_PX) {
			if (row < PLAYERMENU_COUNT) {
				playermenu_select();
			} else {
				playermenu_close(true);
			}
		}
		break;
	case LV_EVENT_PRESS_LOST:
		if (pushing) {
			slide(true);
		}
		break;
	default: break;
	}
}

void playermenu_init(lv_obj_t *parent, int top, bool (*pick)(playermenu_item_t item)) {
	on_pick = pick;
	lv_display_t *display = lv_display_get_default();
	int w = lv_display_get_horizontal_resolution(display);

	veil = lv_obj_create(parent);
	lv_obj_remove_style_all(veil);
	lv_obj_set_pos(veil, 0, top);
	lv_obj_set_size(veil, w, lv_display_get_vertical_resolution(display) - top);
	lv_obj_set_style_bg_color(veil, lv_color_black(), 0);
	lv_obj_set_scrollable(veil, false);
	lv_obj_set_clickable(veil, true);
	static const lv_event_code_t CODES[] = {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST};
	for (size_t i = 0; i < sizeof(CODES) / sizeof(CODES[0]); i++) {
		lv_obj_add_event_cb(veil, touch_cb, CODES[i], NULL);
	}

	sheet = lv_obj_create(veil);
	lv_obj_remove_style_all(sheet);
	lv_obj_set_size(sheet, w, MENU_H);
	lv_obj_set_style_bg_color(sheet, lv_color_hex(GROUND_TOP), 0);
	lv_obj_set_style_bg_grad_color(sheet, lv_color_hex(GROUND_FOOT), 0);
	lv_obj_set_style_bg_grad_dir(sheet, LV_GRAD_DIR_VER, 0);
	lv_obj_set_style_bg_opa(sheet, GROUND_OPA, 0);
	lv_obj_set_scrollable(sheet, false);
	lv_obj_set_clickable(sheet, false);

	for (int i = 0; i < PLAYERMENU_COUNT; i++) {
		rows[i] = lv_obj_create(sheet);
		lv_obj_remove_style_all(rows[i]);
		lv_obj_set_pos(rows[i], 0, i * ROW_H);
		lv_obj_set_size(rows[i], w, ROW_H);
		lv_obj_set_scrollable(rows[i], false);
		lv_obj_set_clickable(rows[i], false);
		lv_obj_add_event_cb(rows[i], row_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

		lv_obj_t *name = lv_label_create(rows[i]);
		lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
		lv_label_set_text(name, tr(LABELS[i]));
		lv_obj_set_size(name, w - 8, lv_font_get_line_height(&font_ipod_row));
		lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
		lv_obj_set_style_text_color(name, lv_color_white(), 0);
		ipodbar_place(name, &font_ipod_row, 4, TEXT_BASE);
	}
	lv_obj_set_hidden(veil, true);
}
