#include "scrollgrip.h"

#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"

#define GRIP_WIDTH 14  // as wide as the strip's in medialist.c
#define ENGAGE_PX 3	   // less than what LVGL calls a scroll (SCROLL_START_LIMIT_PX)
#define SIDEWAYS_PX 8  // the page's own gestures from here
#define HOLD_MS 300	   // before a long press
#define THUMB_MIN 24   // px the thumb counts for, however long the page
#define THUMB_SLACK 12 // a press this near the thumb takes it where it is

static lv_indev_t *pointer;
static lv_obj_t *pressed; // what the finger landed on, while undecided
static lv_obj_t *page;	  // what scrolls
static lv_point_t press_at;
static uint32_t press_tick;
static int grab; // from the thumb's top to the finger
static lv_timer_t *follow;
static lv_style_t held_style;

// `pressed` and `page` empty themselves when their object goes: a tap often takes
// its own page away. lv_obj_is_valid() is no help there, since it reads the
// object it is asked about.
static void gone_cb(lv_event_t *e) {
	if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
		*(lv_obj_t **)lv_event_get_user_data(e) = NULL;
	}
}

static void keep(lv_obj_t **slot, lv_obj_t *obj) {
	*slot = obj;
	lv_obj_add_event_cb(obj, gone_cb, LV_EVENT_DELETE, slot);
}

static void forget(lv_obj_t **slot) {
	if (*slot) {
		lv_obj_remove_event_cb_with_user_data(*slot, gone_cb, slot);
		*slot = NULL;
	}
}

static int range_of(lv_obj_t *obj) { return (int)(lv_obj_get_scroll_top(obj) + lv_obj_get_scroll_bottom(obj)); }

// The page whose scrollbar is under `point`, looking up from what was pressed.
// Something that keeps its drags to itself (a wheel, a row's handle) stops it.
static lv_obj_t *page_at(lv_obj_t *obj, lv_point_t point) {
	for (; obj; obj = lv_obj_get_parent(obj)) {
		if (lv_obj_is_scrollable(obj) && (lv_obj_get_scroll_dir(obj) & LV_DIR_VER) &&
			lv_obj_get_scrollbar_mode(obj) != LV_SCROLLBAR_MODE_OFF && range_of(obj) > 0) {
			lv_area_t a;
			lv_obj_get_coords(obj, &a);
			return point.x > a.x2 - GRIP_WIDTH && point.x <= a.x2 && point.y >= a.y1 && point.y <= a.y2 ? obj : NULL;
		}
		if (!lv_obj_is_scroll_chain_ver(obj)) {
			return NULL;
		}
	}
	return NULL;
}

// Where the thumb is, from the top of its track. False once nothing scrolls.
static bool thumb(int *top, int *size, int *track, int *range) {
	*range = range_of(page);
	*track = (int)lv_obj_get_height(page);
	if (*range <= 0 || *track <= THUMB_MIN) {
		return false;
	}
	*size = LV_MAX(THUMB_MIN, (int)((int64_t)*track * *track / (*track + *range)));
	int at = LV_CLAMP(0, (int)lv_obj_get_scroll_top(page), *range);
	*top = (int)((int64_t)(*track - *size) * at / *range);
	return *size < *track;
}

static void drag(void) {
	int top, size, track, range;
	if (!thumb(&top, &size, &track, &range)) {
		return;
	}
	lv_point_t p;
	lv_area_t a;
	lv_indev_get_point(pointer, &p);
	lv_obj_get_coords(page, &a);
	int want = LV_CLAMP(0, (int)(p.y - a.y1) - grab, track - size);
	if (want != top) { // a finger at rest leaves the page exactly where it is
		lv_obj_scroll_to_y(page, (int32_t)((int64_t)want * range / (track - size)), LV_ANIM_OFF);
	}
}

static void let_go(void) {
	if (follow) {
		lv_timer_delete(follow);
		follow = NULL;
		if (page) {
			lv_obj_remove_style(page, &held_style, LV_PART_SCROLLBAR);
			lv_obj_remove_style(page, &held_style, LV_PART_SCROLLBAR | LV_STATE_SCROLLED);
		}
	}
	forget(&page);
}

static void follow_cb(lv_timer_t *t) {
	(void)t;
	if (!page || lv_indev_get_state(pointer) != LV_INDEV_STATE_PRESSED) {
		let_go();
		return;
	}
	drag();
}

static void take_hold(void) {
	int top, size, track, range;
	if (!thumb(&top, &size, &track, &range)) {
		forget(&page);
		return;
	}
	// On the thumb: it stays under the finger as it is. Elsewhere on the track:
	// it comes to the finger.
	lv_area_t a;
	lv_obj_get_coords(page, &a);
	int start = (int)(press_at.y - a.y1);
	grab = start >= top - THUMB_SLACK && start <= top + size + THUMB_SLACK ? start - top : size / 2;

	static bool styled;
	if (!styled) {
		styled = true;
		lv_style_init(&held_style);
		lv_style_set_width(&held_style, theme_is_fixed() ? THEME_IPOD_SCROLLBAR_W : 8);
		lv_style_set_bg_opa(&held_style, LV_OPA_COVER);
	}
	// The iPod's keeps its shape when it is held, and only darkens.
	lv_style_set_bg_color(&held_style, theme_is_fixed() ? lv_color_hex(0x5c6475) : theme()->accent);
	lv_obj_add_style(page, &held_style, LV_PART_SCROLLBAR);
	lv_obj_add_style(page, &held_style, LV_PART_SCROLLBAR | LV_STATE_SCROLLED);

	follow = lv_timer_create(follow_cb, 16, NULL);
	drag();
}

static void pressing_cb(lv_event_t *e) {
	if (!page || follow) {
		return;
	}
	if (switcher_back_drag_active() || player_sheet_drag_active() || lv_indev_get_scroll_obj(pointer)) {
		forget(&page);
		return;
	}
	lv_point_t p;
	lv_indev_get_point(pointer, &p);
	int dx = LV_ABS(p.x - press_at.x), dy = LV_ABS(p.y - press_at.y);
	if (dx >= SIDEWAYS_PX && dx > dy) {
		forget(&page);
		return;
	}
	if ((dy < ENGAGE_PX || dy < dx) && lv_tick_elaps(press_tick) < HOLD_MS) {
		return;
	}
	take_hold();
	if (follow) {
		// The rest of this press is the scrollbar's: no scroll, click, long press,
		// swipe back or swipe home comes of it.
		switcher_claim_press();
		lv_indev_wait_release(pointer);
		lv_obj_send_event(lv_event_get_current_target(e), LV_EVENT_PRESS_LOST, pointer);
	}
}

static void unwatch(void) {
	if (pressed) {
		lv_obj_remove_event_cb(pressed, pressing_cb);
		forget(&pressed);
	}
}

static void pointer_cb(lv_event_t *e) {
	lv_event_code_t code = lv_event_get_code(e);
	if (code != LV_EVENT_PRESSED && code != LV_EVENT_RELEASED) {
		return;
	}
	unwatch();
	let_go();
	if (code == LV_EVENT_RELEASED) {
		return;
	}
	lv_obj_t *obj = lv_event_get_param(e);
	pointer = lv_event_get_user_data(e);
	lv_indev_get_point(pointer, &press_at);
	lv_obj_t *under = page_at(obj, press_at);
	if (under) {
		keep(&page, under);
		keep(&pressed, obj);
		press_tick = lv_tick_get();
		// Ahead of the object's own, and of the scroll LVGL would start.
		lv_obj_add_event_cb(obj, pressing_cb, LV_EVENT_PRESSING | LV_EVENT_PREPROCESS, NULL);
	}
}

void scrollgrip_attach(lv_indev_t *indev) { lv_indev_add_event_cb(indev, pointer_cb, LV_EVENT_ALL, indev); }
