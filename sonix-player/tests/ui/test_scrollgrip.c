// Taking hold of a scrollbar: the real scrollgrip.c on real LVGL pages, with a
// pointer that is told where it is. The page follows the scrollbar when the
// press is on the right edge, and everything else a finger does is as before.

#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/scrollgrip.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"

#include <stdio.h>
#include <string.h>

#define W 240
#define H 320
#define TOP 40
#define ROWS 60
#define ROW_H 40

static int failures;
#define CHECK(cond)                                                                                                   \
	do {                                                                                                              \
		if (!(cond)) {                                                                                                \
			printf("FAIL %s:%d  %s\n", __func__, __LINE__, #cond);                                                    \
			failures++;                                                                                               \
		}                                                                                                             \
	} while (0)

lv_font_t font_ui_14; // LVGL's default font in the headless configuration

static bool back_drag, sheet_drag;
static int claimed;
bool switcher_back_drag_active(void) { return back_drag; }
bool player_sheet_drag_active(void) { return sheet_drag; }
void switcher_claim_press(void) { claimed++; }
const theme_palette_t *theme(void) {
	static theme_palette_t palette;
	return &palette;
}

static uint32_t now;
static uint32_t tick_cb(void) { return now; }
static lv_point_t finger;
static bool down;
static void read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
	(void)indev;
	data->point = finger;
	data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
	(void)a;
	(void)px;
	lv_display_flush_ready(d);
}

static void run(int ms) {
	for (; ms > 0; ms -= 5) {
		now += 5;
		lv_timer_handler();
	}
}
static void press(int x, int y) {
	finger = (lv_point_t){x, y};
	down = true;
	run(40);
}
static void move(int x, int y) {
	int fx = finger.x, fy = finger.y;
	for (int i = 1; i <= 10; i++) {
		finger = (lv_point_t){fx + (x - fx) * i / 10, fy + (y - fy) * i / 10};
		run(35);
	}
}
static void release(void) {
	down = false;
	run(1500);
}

static lv_obj_t *page;
static int clicks, long_presses;
static void click_cb(lv_event_t *e) {
	(void)e;
	clicks++;
}
static void long_cb(lv_event_t *e) {
	(void)e;
	long_presses++;
}

static void build(int rows) {
	if (page) {
		lv_obj_delete(page);
	}
	page = lv_obj_create(lv_screen_active());
	lv_obj_remove_style_all(page);
	lv_obj_set_pos(page, 0, TOP);
	lv_obj_set_size(page, W, H - TOP);
	for (int i = 0; i < rows; i++) {
		lv_obj_t *row = lv_obj_create(page);
		lv_obj_remove_style_all(row);
		lv_obj_set_pos(row, 0, i * ROW_H);
		lv_obj_set_size(row, W, ROW_H);
		lv_obj_add_event_cb(row, click_cb, LV_EVENT_CLICKED, NULL);
		lv_obj_add_event_cb(row, long_cb, LV_EVENT_LONG_PRESSED, NULL);
	}
	lv_obj_update_layout(page);
	clicks = long_presses = claimed = 0;
	back_drag = sheet_drag = false;
	run(50);
}
static int at(void) { return (int)lv_obj_get_scroll_y(page); }
static int bottom(void) { return ROWS * ROW_H - (H - TOP); }

// From the thumb at the top to the foot of the track: the whole page.
static void test_drag(void) {
	build(ROWS);
	press(W - 5, TOP + 10);
	CHECK(at() == 0);
	move(W - 5, H - 1);
	CHECK(at() >= bottom() - 5 && at() <= bottom());
	move(W - 60, TOP + 10); // off the bar sideways it is still held
	CHECK(at() == 0);
	move(W - 60, 180);
	int middle = at();
	CHECK(middle > bottom() / 3 && middle < bottom() * 2 / 3);
	release();
	CHECK(at() == middle); // no throw after it
	CHECK(clicks == 0 && long_presses == 0 && claimed == 1);
}

// Held without moving, away from the thumb: the thumb comes to the finger.
static void test_hold(void) {
	build(ROWS);
	press(W - 3, H - 20);
	CHECK(at() == 0);
	run(400);
	CHECK(at() > bottom() * 3 / 4);
	run(1000);
	release();
	CHECK(clicks == 0 && long_presses == 0 && claimed == 1);

	// On the thumb: it stays where it was.
	build(ROWS);
	press(W - 3, TOP + 8);
	run(600);
	CHECK(at() == 0 && claimed == 1);
	release();
}

static void test_untouched(void) {
	// A tap on the edge is the row's.
	build(ROWS);
	press(W - 5, 200);
	release();
	CHECK(clicks == 1 && at() == 0 && claimed == 0);

	// So is a tap after a drag: nothing is left behind on the row.
	press(W - 5, TOP + 10);
	move(W - 5, 200);
	release();
	int was = at();
	press(100, 200);
	release();
	CHECK(clicks == 2 && at() == was);

	// Elsewhere the page scrolls by the finger's length, and holds are long presses.
	build(ROWS);
	press(100, 250);
	move(100, 150);
	CHECK(at() > 50 && at() <= 100 && claimed == 0);
	release();
	build(ROWS);
	press(100, 200);
	run(700);
	release();
	CHECK(long_presses == 1 && at() == 0 && claimed == 0);

	// Sideways from the edge is the page's own gesture.
	build(ROWS);
	press(W - 5, 200);
	move(W - 100, 202);
	run(500);
	CHECK(at() == 0 && claimed == 0);
	release();

	// And so is a press the switcher or the player's sheet already has.
	build(ROWS);
	back_drag = true;
	press(W - 5, 200);
	run(600);
	CHECK(claimed == 0);
	release();
	build(ROWS);
	sheet_drag = true;
	press(W - 5, 200);
	run(600);
	CHECK(claimed == 0);
	release();

	// A page that fits has no scrollbar to hold, nor one that hides it.
	build(3);
	press(W - 5, TOP + 20);
	run(700);
	release();
	CHECK(claimed == 0 && long_presses == 1);
	build(ROWS);
	lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_OFF);
	press(W - 5, 200);
	run(700);
	release();
	CHECK(claimed == 0 && long_presses == 1);
}

// The page or the row can go while the finger is on it.
static void test_deleted(void) {
	build(ROWS);
	press(W - 5, TOP + 10);
	move(W - 5, 150);
	CHECK(claimed == 1);
	lv_obj_delete(page);
	page = NULL;
	run(200);
	release();

	build(ROWS);
	press(W - 5, 200);
	lv_obj_clean(page);
	run(600);
	release();

	// Over and over: a page that goes with the finger on it, before and after its
	// scrollbar is held, and nothing of it is touched by the presses that follow.
	for (int i = 0; i < 20; i++) {
		build(ROWS);
		press(W - 5, TOP + 10);
		if (i % 2) {
			move(W - 5, 150);
		}
		lv_obj_delete(page);
		page = NULL;
		if (i % 4 < 2) {
			build(ROWS);
		}
		release();
	}

	build(ROWS);
	press(W - 5, TOP + 10);
	move(W - 5, H - 1);
	CHECK(at() >= bottom() - 5);
	release();
	// Nothing left on the page once the finger is up.
	CHECK(lv_obj_get_event_count(page) == 0);
}

int main(void) {
	font_ui_14 = lv_font_montserrat_14;
	lv_init();
	lv_tick_set_cb(tick_cb);
	static uint8_t buf[W * 40 * 4];
	lv_display_t *d = lv_display_create(W, H);
	lv_display_set_flush_cb(d, flush_cb);
	lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
	lv_indev_t *indev = lv_indev_create();
	lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(indev, read_cb);
	scrollgrip_attach(indev);

	test_drag();
	test_hold();
	test_untouched();
	test_deleted();
	printf("scrollgrip: %s\n", failures ? "FAIL" : "PASS");
	return failures != 0;
}
