#include "wheel.h"

#include <string.h>

#include "lvgl/src/misc/lv_area_private.h"
#include "lvgl/src/misc/lv_event_private.h"

#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"

// Where a choice is kept as: the object, and its place in the content of what
// scrolls it. The place outlives the object -- a long list has a dozen rows
// that are handed from entry to entry as it scrolls -- so it is the place that
// is the choice, and the object is looked up from it.
typedef struct {
	lv_obj_t *root;
	int32_t x, y;
} place_t;

#define SCREEN_W lv_display_get_horizontal_resolution(lv_display_get_default())
#define SCREEN_H lv_display_get_vertical_resolution(lv_display_get_default())
#define EXEMPT_MAX 20
#define PLACES_MAX 16
#define SAME_PLACE_PX 3
#define HEADER_H 64		  // a page's corner buttons are above this line...
#define HEADER_BTN_MAX 46 // ...and no larger than this
#define SETTLE_MS 60
#define STREAK_GAP_MS 220 // a key held down repeats faster than this
#define PAGE_SCROLL_PX 40
#define FIXED_APART 100000000

static lv_obj_t *exempt[EXEMPT_MAX];
static int exempt_count;

static place_t places[PLACES_MAX]; // newest first
static int place_count;

static lv_obj_t *chosen_root; // the page or card the choice is on
static lv_obj_t *chosen;	  // NULL when its row is not there just now
static lv_obj_t *painted;	  // what wears the bar: the object, or the row it is in
static lv_obj_t *scroller;	  // what scrolls it, or NULL
static int32_t chosen_x, chosen_y;
static lv_timer_t *settle_timer;
static lv_obj_t *start_root, *start_obj; // where a page asked to begin
static lv_style_t style_bar, style_ink, style_glyph;

// ---------------------------------------------------------------------------
// what can be chosen
// ---------------------------------------------------------------------------

static bool takes_tap(lv_obj_t *obj) {
	if (!lv_obj_is_clickable(obj) || lv_obj_has_state(obj, LV_STATE_DISABLED)) {
		return false;
	}
	if (lv_obj_check_type(obj, &lv_switch_class)) {
		return true;
	}
	if (lv_obj_check_type(obj, &lv_slider_class) || lv_obj_check_type(obj, &lv_roller_class) ||
		lv_obj_check_type(obj, &lv_textarea_class) || lv_obj_check_type(obj, &lv_buttonmatrix_class)) {
		return false;
	}
	uint32_t count = lv_obj_get_event_count(obj);
	for (uint32_t i = 0; i < count; i++) {
		uint32_t filter = lv_obj_get_event_dsc(obj, i)->filter & ~(uint32_t)(LV_EVENT_PREPROCESS | LV_EVENT_MARKED_DELETING);
		if (filter == LV_EVENT_CLICKED || filter == LV_EVENT_SHORT_CLICKED) {
			return true;
		}
	}
	return false;
}

static lv_obj_t *scroller_of(lv_obj_t *obj, lv_obj_t *root) {
	for (lv_obj_t *p = lv_obj_get_parent(obj); p; p = lv_obj_get_parent(p)) {
		if (lv_obj_is_scrollable(p) && (lv_obj_get_scroll_dir(p) & LV_DIR_VER) &&
			lv_obj_get_scroll_top(p) + lv_obj_get_scroll_bottom(p) > 0) {
			return p;
		}
		if (p == root) {
			break;
		}
	}
	return NULL;
}

static void place_of(lv_obj_t *obj, lv_obj_t *in, int32_t *x, int32_t *y) {
	lv_area_t a;
	lv_obj_get_coords(obj, &a);
	*x = a.x1;
	if (in) {
		*y = a.y1 + lv_obj_get_scroll_y(in);
	} else {
		// What does not scroll stands above or below all that does.
		*y = a.y1 + (a.y1 < SCREEN_H / 2 ? -FIXED_APART : FIXED_APART);
	}
}

// Every object that can be chosen is shown to `see`, parents before children,
// and nothing inside one of them: a row's own ellipsis is for a finger.
typedef struct {
	lv_obj_t *root;
	bool is_page;
	void (*see)(lv_obj_t *obj, lv_obj_t *in, int32_t x, int32_t y, void *user);
	void *user;
} walk_t;

static void walk(const walk_t *w, lv_obj_t *obj) {
	uint32_t count = lv_obj_get_child_count(obj);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *child = lv_obj_get_child(obj, (int32_t)i);
		if (lv_obj_is_hidden(child)) {
			continue;
		}
		if (!takes_tap(child)) {
			walk(w, child);
			continue;
		}
		lv_obj_t *in = scroller_of(child, w->root);
		lv_area_t a;
		lv_obj_get_coords(child, &a);
		bool corner = w->is_page && !in && a.y1 < HEADER_H && lv_area_get_width(&a) <= HEADER_BTN_MAX &&
					  lv_area_get_height(&a) <= HEADER_BTN_MAX;
		if (corner || lv_area_get_height(&a) < 8 || a.x2 < 0 || a.x1 >= SCREEN_W) {
			continue;
		}
		int32_t x, y;
		place_of(child, in, &x, &y);
		w->see(child, in, x, y, w->user);
	}
}

static bool is_exempt(const lv_obj_t *root) {
	for (int i = 0; i < exempt_count; i++) {
		if (exempt[i] == root) {
			return true;
		}
	}
	return false;
}

void wheel_exempt(lv_obj_t *root) {
	if (root && !is_exempt(root) && exempt_count < EXEMPT_MAX) {
		exempt[exempt_count++] = root;
	}
}

// What is on top and has the keys: a card over the page, else the page. NULL
// when that is something the wheel has no business with.
static lv_obj_t *top_root(bool *is_page) {
	*is_page = false;
	if (player_sheet_is_open() && !lv_obj_is_hidden(player_screen)) {
		// A card can stand over the player, and is then what the keys work.
		lv_obj_t *top = lv_layer_top();
		for (int32_t i = (int32_t)lv_obj_get_child_count(top) - 1; i >= 0; i--) {
			if (lv_obj_get_child(top, i) == player_screen) {
				return NULL;
			}
			lv_obj_t *over = lv_obj_get_child(top, i);
			if (!lv_obj_is_hidden(over) && lv_obj_is_clickable(over) &&
				lv_obj_get_height(over) >= SCREEN_H * 9 / 10 &&
				lv_obj_get_width(over) >= SCREEN_W * 9 / 10) {
				return is_exempt(over) ? NULL : over;
			}
		}
		return NULL;
	}
	lv_obj_t *top = lv_layer_top();
	lv_area_t screen = {0, 0, SCREEN_W - 1, SCREEN_H - 1};
	for (int32_t i = (int32_t)lv_obj_get_child_count(top) - 1; i >= 0; i--) {
		lv_obj_t *over = lv_obj_get_child(top, i);
		if (lv_obj_is_hidden(over) || over == player_screen || !lv_obj_is_clickable(over)) {
			continue;
		}
		lv_area_t a, seen;
		lv_obj_get_coords(over, &a);
		if (lv_area_intersect(&seen, &a, &screen) && lv_area_get_width(&seen) >= lv_area_get_width(&screen) * 9 / 10 &&
			lv_area_get_height(&seen) >= lv_area_get_height(&screen) * 9 / 10) {
			return is_exempt(over) ? NULL : over;
		}
	}
	*is_page = true;
	return is_exempt(lv_screen_active()) ? NULL : lv_screen_active();
}

// ---------------------------------------------------------------------------
// the bar
// ---------------------------------------------------------------------------

static void ink_set(lv_obj_t *obj, bool on) {
	uint32_t count = lv_obj_get_child_count(obj);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *child = lv_obj_get_child(obj, (int32_t)i);
		lv_style_t *style = lv_obj_check_type(child, &lv_label_class) ? &style_ink : NULL;
		// A glyph takes the ink; a picture, which nothing tints, keeps its own.
		if (lv_obj_check_type(child, &lv_image_class) &&
			(!on || lv_obj_get_style_image_recolor_opa(child, 0) > LV_OPA_TRANSP)) {
			style = &style_glyph;
		}
		if (style) {
			lv_obj_remove_style(child, style, WHEEL_CHOSEN);
			if (on) {
				lv_obj_add_style(child, style, WHEEL_CHOSEN);
			}
			lv_obj_set_state(child, WHEEL_CHOSEN, on);
		}
		if (!lv_obj_check_type(child, &lv_switch_class)) {
			ink_set(child, on);
		}
	}
}

static void painted_deleted_cb(lv_event_t *e) {
	(void)e;
	painted = NULL;
	chosen = NULL;
}

static void unpaint(void) {
	if (!painted) {
		return;
	}
	lv_obj_remove_event_cb(painted, painted_deleted_cb);
	lv_obj_remove_state(painted, WHEEL_CHOSEN);
	lv_obj_remove_style(painted, &style_bar, WHEEL_CHOSEN);
	ink_set(painted, false);
	painted = NULL;
}

// A switch is thrown, but it is its row that is chosen.
static lv_obj_t *row_of(lv_obj_t *obj) {
	return lv_obj_check_type(obj, &lv_switch_class) ? lv_obj_get_parent(obj) : obj;
}

static void paint(lv_obj_t *obj) {
	lv_obj_t *row = obj ? row_of(obj) : NULL;
	if (row == painted) {
		return;
	}
	unpaint();
	if (!row) {
		return;
	}
	painted = row;
	lv_obj_add_style(row, &style_bar, WHEEL_CHOSEN);
	lv_obj_add_state(row, WHEEL_CHOSEN);
	ink_set(row, true);
	lv_obj_add_event_cb(row, painted_deleted_cb, LV_EVENT_DELETE, NULL);
}

// ---------------------------------------------------------------------------
// the choice
// ---------------------------------------------------------------------------

typedef struct {
	int32_t x, y;	  // what is asked about
	int direction;	  // 0 the object there; 1 the next after it; -1 the one before
	bool in_sight;	  // only what is wholly on screen
	lv_obj_t *obj, *in;
	int32_t found_x, found_y;
} search_t;

static int order(int32_t ax, int32_t ay, int32_t bx, int32_t by) {
	if (LV_ABS(ay - by) > SAME_PLACE_PX) {
		return ay < by ? -1 : 1;
	}
	return LV_ABS(ax - bx) <= SAME_PLACE_PX ? 0 : ax < bx ? -1 : 1;
}

static void search_cb(lv_obj_t *obj, lv_obj_t *in, int32_t x, int32_t y, void *user) {
	search_t *s = user;
	if (s->in_sight) {
		lv_area_t a, view;
		lv_obj_get_coords(obj, &a);
		lv_obj_get_coords(in ? in : lv_obj_get_screen(obj), &view);
		if (a.y1 < view.y1 || (a.y2 > view.y2 && a.y1 > view.y1)) {
			return;
		}
	}
	int at = order(x, y, s->x, s->y);
	if (s->direction == 0 ? at != 0 : at != s->direction) {
		return;
	}
	if (s->obj && s->direction != 0 && order(x, y, s->found_x, s->found_y) != -s->direction) {
		return; // further off than the one already found
	}
	s->obj = obj, s->in = in, s->found_x = x, s->found_y = y;
}

static bool search(lv_obj_t *root, bool is_page, search_t *s) {
	s->obj = NULL;
	walk_t w = {root, is_page, search_cb, s};
	walk(&w, root);
	return s->obj != NULL;
}

static void scrolled_cb(lv_event_t *e);
static void scroller_deleted_cb(lv_event_t *e) {
	(void)e;
	scroller = NULL;
}

static void watch(lv_obj_t *in) {
	if (in == scroller) {
		return;
	}
	if (scroller) {
		lv_obj_remove_event_cb(scroller, scrolled_cb);
		lv_obj_remove_event_cb(scroller, scroller_deleted_cb);
	}
	scroller = in;
	if (in) {
		// After the page's own handler, which is the one that deals the rows out.
		lv_obj_add_event_cb(in, scrolled_cb, LV_EVENT_SCROLL, NULL);
		lv_obj_add_event_cb(in, scroller_deleted_cb, LV_EVENT_DELETE, NULL);
	}
}

static void choose(lv_obj_t *root, lv_obj_t *obj, lv_obj_t *in) {
	chosen_root = root;
	chosen = obj;
	place_of(obj, in, &chosen_x, &chosen_y);
	watch(in);
	paint(obj);
}

// The list has moved under the choice: the row that stands at its place now may
// be another object than the one that did.
static void rebind(void) {
	if (!chosen_root) {
		return;
	}
	if (chosen && !lv_obj_is_hidden(chosen)) {
		int32_t x, y;
		place_of(chosen, scroller, &x, &y);
		if (order(x, y, chosen_x, chosen_y) == 0) {
			return;
		}
	}
	search_t s = {.x = chosen_x, .y = chosen_y};
	search(chosen_root, chosen_root == lv_screen_active(), &s);
	chosen = s.obj;
	paint(chosen);
}

static void scrolled_cb(lv_event_t *e) {
	(void)e;
	rebind();
}

static void remember(void) {
	if (!chosen_root) {
		return;
	}
	int at = 0;
	while (at < place_count && places[at].root != chosen_root) {
		at++;
	}
	if (at == place_count) {
		if (place_count < PLACES_MAX) {
			place_count++;
		}
		at = place_count - 1;
	}
	memmove(&places[1], &places[0], (size_t)at * sizeof(places[0]));
	places[0] = (place_t){chosen_root, chosen_x, chosen_y};
}

static void forget_choice(void) {
	unpaint();
	watch(NULL);
	chosen = NULL;
	chosen_root = NULL;
}

// The first row in sight, or failing that the first there is.
static bool choose_first(lv_obj_t *root, bool is_page) {
	search_t s = {.x = INT32_MIN / 2, .y = INT32_MIN / 2, .direction = 1, .in_sight = true};
	if (!search(root, is_page, &s)) {
		s.in_sight = false;
		if (!search(root, is_page, &s)) {
			return false;
		}
	}
	choose(root, s.obj, s.in);
	return true;
}

static bool in_sight(lv_obj_t *obj) {
	if (!scroller) {
		return true;
	}
	lv_area_t a, view, seen;
	lv_obj_get_coords(obj, &a);
	lv_obj_get_coords(scroller, &view);
	return lv_area_intersect(&seen, &a, &view);
}

// Brings the choice to what is on top now. False when nothing there can be
// chosen. `fresh` reports that there was no choice and now there is.
static bool settle(bool restore, bool *fresh) {
	if (fresh) {
		*fresh = false;
	}
	bool is_page;
	lv_obj_t *root = top_root(&is_page);
	if (!root) {
		remember();
		forget_choice();
		return false;
	}
	lv_obj_update_layout(root);
	if (root == start_root) {
		lv_obj_t *obj = start_obj;
		start_root = start_obj = NULL;
		if (!lv_obj_is_hidden(obj) && takes_tap(obj)) {
			if (root != chosen_root) {
				remember();
			}
			choose(root, obj, scroller_of(obj, root));
			return true;
		}
	}
	if (root == chosen_root) {
		rebind();
		if (chosen && in_sight(chosen)) {
			return true;
		}
	} else {
		remember();
		forget_choice();
		for (int i = 0; restore && i < place_count; i++) {
			search_t s = {.x = places[i].x, .y = places[i].y};
			if (places[i].root == root && search(root, is_page, &s)) {
				choose(root, s.obj, s.in);
				return true;
			}
		}
	}
	if (fresh) {
		*fresh = true;
	}
	return choose_first(root, is_page);
}

static void settle_timer_cb(lv_timer_t *timer) {
	lv_timer_pause(timer);
	settle(true, NULL);
}

static void settle_soon(void) {
	if (settle_timer) {
		lv_timer_reset(settle_timer);
		lv_timer_resume(settle_timer);
	}
}

void wheel_page_shown(lv_obj_t *screen, bool forward) {
	if (chosen_root != screen) {
		remember();
	}
	forget_choice();
	if (screen != start_root) {
		start_root = start_obj = NULL;
	}
	for (int i = 0; forward && i < place_count; i++) {
		if (places[i].root == screen) {
			memmove(&places[i], &places[i + 1], (size_t)(place_count - i - 1) * sizeof(places[0]));
			place_count--;
			break;
		}
	}
	settle_soon(); // the page fills itself as it comes up
}

void wheel_refresh(void) { settle_soon(); }

void wheel_start_at(lv_obj_t *screen, lv_obj_t *obj) {
	start_root = screen;
	start_obj = obj;
	settle_soon();
}

lv_obj_t *wheel_chosen(void) { return chosen; }

// A finger chooses what it taps, so that coming back finds it chosen.
static void tapped_cb(lv_event_t *e) {
	lv_obj_t *obj = lv_event_get_param(e);
	bool is_page;
	lv_obj_t *root = top_root(&is_page);
	for (; obj && root && obj != root; obj = lv_obj_get_parent(obj)) {
		int32_t x, y;
		lv_obj_t *in = scroller_of(obj, root);
		place_of(obj, in, &x, &y);
		search_t s = {.x = x, .y = y};
		if (takes_tap(obj) && search(root, is_page, &s) && s.obj == obj) {
			if (root != chosen_root) {
				remember();
			}
			choose(root, obj, in);
			break;
		}
	}
	settle_soon();
}

// ---------------------------------------------------------------------------
// the keys
// ---------------------------------------------------------------------------

// A page with nothing to choose but more than a screenful to say.
static lv_obj_t *reading_matter(lv_obj_t *obj) {
	uint32_t count = lv_obj_get_child_count(obj);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *child = lv_obj_get_child(obj, (int32_t)i);
		if (lv_obj_is_hidden(child)) {
			continue;
		}
		if (lv_obj_is_scrollable(child) && lv_obj_get_scroll_top(child) + lv_obj_get_scroll_bottom(child) > 8) {
			return child;
		}
		lv_obj_t *deeper = reading_matter(child);
		if (deeper) {
			return deeper;
		}
	}
	return NULL;
}

static void scroll_within(lv_obj_t *obj, int32_t by) {
	int32_t room = by > 0 ? lv_obj_get_scroll_bottom(obj) : lv_obj_get_scroll_top(obj);
	by = LV_CLAMP(-LV_MAX(room, 0), by, LV_MAX(room, 0));
	if (by) {
		lv_obj_scroll_by(obj, 0, -by, LV_ANIM_OFF);
	}
}

static bool step(bool is_page, bool down) {
	search_t s = {.x = chosen_x, .y = chosen_y, .direction = down ? 1 : -1};
	if (!search(chosen_root, is_page, &s)) {
		if (!scroller) {
			return false;
		}
		// Past the last row there is there may be one not made yet.
		int32_t before = lv_obj_get_scroll_y(scroller);
		scroll_within(scroller, down ? PAGE_SCROLL_PX : -PAGE_SCROLL_PX);
		if (lv_obj_get_scroll_y(scroller) == before || !search(chosen_root, is_page, &s)) {
			return false;
		}
	}
	// The place first: a scroll deals the rows out again around it.
	choose(chosen_root, s.obj, s.in);
	lv_obj_scroll_to_view_recursive(row_of(s.obj), LV_ANIM_OFF);
	rebind();
	return chosen != NULL;
}

bool wheel_turn(bool down) {
	static uint32_t last;
	static int streak;
	static bool last_down;
	bool held = lv_tick_elaps(last) < STREAK_GAP_MS && down == last_down;
	last = lv_tick_get();
	last_down = down;
	streak = held ? streak + 1 : 0;

	bool is_page;
	lv_obj_t *root = top_root(&is_page);
	bool fresh;
	if (!settle(true, &fresh)) {
		lv_obj_t *text = root ? reading_matter(root) : NULL;
		if (text) {
			scroll_within(text, down ? PAGE_SCROLL_PX : -PAGE_SCROLL_PX);
		}
		return root != NULL; // with nothing to move on it is still no skip
	}
	if (fresh) {
		return true; // the first click shows where the choice is
	}
	// The longer it is held the faster it goes, as the wheel did.
	int steps = streak > 60 ? 12 : streak > 35 ? 6 : streak > 15 ? 3 : 1;
	while (steps-- > 0 && step(is_page, down)) {
	}
	return true;
}

bool wheel_select(void) {
	bool fresh;
	if (!settle(true, &fresh)) {
		bool is_page;
		lv_obj_t *root = top_root(&is_page);
		return root && reading_matter(root);
	}
	if (fresh) {
		return true;
	}
	lv_obj_t *obj = chosen;
	lv_obj_scroll_to_view_recursive(row_of(obj), LV_ANIM_OFF);
	rebind();
	if (!chosen) {
		return true;
	}
	obj = chosen;
	remember();
	if (lv_obj_check_type(obj, &lv_switch_class)) {
		lv_obj_set_state(obj, LV_STATE_CHECKED, !lv_obj_has_state(obj, LV_STATE_CHECKED));
		lv_obj_send_event(obj, LV_EVENT_VALUE_CHANGED, NULL);
	} else {
		lv_obj_send_event(obj, LV_EVENT_CLICKED, NULL);
	}
	settle_soon();
	return true;
}

bool wheel_dismiss(void) {
	bool is_page;
	lv_obj_t *root = top_root(&is_page);
	settle_soon();
	if (!root || is_page) {
		return false;
	}
	if (takes_tap(root)) {
		lv_obj_send_event(root, LV_EVENT_CLICKED, NULL);
	}
	return true; // a question that has to be answered is not walked away from
}

void wheel_init(void) {
	lv_style_init(&style_bar);
	lv_style_set_bg_color(&style_bar, lv_color_hex(WHEEL_BLUE_TOP));
	lv_style_set_bg_grad_color(&style_bar, lv_color_hex(WHEEL_BLUE_FOOT));
	lv_style_set_bg_grad_dir(&style_bar, LV_GRAD_DIR_VER);
	lv_style_set_bg_opa(&style_bar, LV_OPA_COVER);
	lv_style_init(&style_ink);
	lv_style_set_text_color(&style_ink, lv_color_white());
	lv_style_init(&style_glyph);
	lv_style_set_image_recolor(&style_glyph, lv_color_white());
	lv_style_set_image_recolor_opa(&style_glyph, LV_OPA_COVER);

	settle_timer = lv_timer_create(settle_timer_cb, SETTLE_MS, NULL);
	lv_timer_pause(settle_timer);
	for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev)) {
		if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
			lv_indev_add_event_cb(indev, tapped_cb, LV_EVENT_SHORT_CLICKED, NULL);
		}
	}
}
