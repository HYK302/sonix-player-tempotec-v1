#include "screenlock.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "src/gui/extras/lockpicture.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/ipodbar.h"
#include "src/gui/shell/ipodmarks.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/wheel.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/clock.h"
#include "src/system/device/power.h"
#include "src/system/playback/device_state.h"

#define SECTION "screenlock"
#define DIGITS 4

// Measured off a picture of the fifth nano's. Its screen was 56 pixels longer
// than this one: what is on it has kept its size, and the air between has not.
#define BAR_H 20
#define LOCK_Y 66
#define DIAL_W 171
#define DIAL_H 48
#define DIAL_Y 229
#define CELL_PITCH 40
#define CELL_W 23
#define CELL_H 35
#define CELL_Y 4
#define DIGIT_BASE 32 // from the top of the dial
#define ASK_BASE 304
#define TURN_PX 16 // how far a finger goes for one digit

typedef struct {
	int at;
	uint32_t rgb;
} stop_t;

static const stop_t BAR[] = {{0, 0x485158}, {5, 0x3e4849}, {10, 0x323d40}, {14, 0x293335}, {18, 0x22282b}, {19, 0x161d20}};
static const stop_t GROUND[] = {{20, 0x9dd3e2},	 {32, 0x97d1e1},  {60, 0x8dcadc},  {92, 0x80bdcf},	{116, 0x6fb1c1},
								{140, 0x5f9aab}, {164, 0x528c9b}, {188, 0x4b7b87}, {212, 0x487280}, {244, 0x436a79},
								{272, 0x3d6272}, {300, 0x365a6a}, {319, 0x315262}};
static const stop_t DIAL[] = {{0, 0x5c7478},  {4, 0x536669},  {7, 0x465757},  {9, 0x384343},  {12, 0x2d3130},
							  {16, 0x252423}, {22, 0x1c1c1b}, {43, 0x19191a}, {45, 0x293234}, {47, 0x2a3c44}};
static const stop_t CELL[] = {{0, 0x1cbcc8}, {2, 0x10e2ea}, {4, 0x0aeaf4},	{7, 0x0fdff0}, {12, 0x1cc6ee},
							  {17, 0x08b2f0}, {22, 0x069fe2}, {27, 0x0a86da}, {31, 0x037adb}, {34, 0x0a68b6}};
static const lv_opa_t UNDER[] = {97, 60, 34, 14}; // the dial's shadow, downward
#define STOPS(a) a, (int)(sizeof(a) / sizeof((a)[0]))

typedef enum { ASK, CHOOSE, AGAIN } stage_t;
typedef enum { TO_UNLOCK, TO_RESET, TO_FORGET } purpose_t; // what the code is asked for

static lv_obj_t *menu_screen;
static ipodmenu_t *menu;
static const char *root;
static int screen_w, screen_h;

static lv_obj_t *veil, *title, *dial, *clock_label;
static lv_obj_t *cells[DIGITS], *numbers[DIGITS];
static ipodmarks_t marks;
static stage_t stage;
static purpose_t purpose;
static int entered[DIGITS];
static int at; // the digit being chosen; DIGITS once all are
static char first[DIGITS + 1];
static bool locked;

static bool has_code(void) { return strlen(config_get(SECTION, "code", "")) == DIGITS; }

static void say(const char *tag) { lv_label_set_text(title, tr(tag)); }

static void prompt(void) {
	say(stage == ASK ? "screenlock_enter" : stage == CHOOSE ? "screenlock_choose" : "screenlock_again");
}

static void repaint(void) {
	for (int i = 0; i < DIGITS; i++) {
		lv_label_set_text_fmt(numbers[i], "%d", entered[i]);
	}
	lv_obj_invalidate(dial);
}

static void ask(stage_t which) {
	stage = which;
	at = 0;
	memset(entered, 0, sizeof(entered));
	prompt();
	repaint();
}

static void bar_refresh(void) {
	char text[16];
	time_t now = time(NULL);
	struct tm local;
	localtime_r(&now, &local);
	clock_format_hm(text, sizeof(text), local.tm_hour, local.tm_min);
	if (strcmp(lv_label_get_text(clock_label), text) != 0) {
		lv_label_set_text(clock_label, text);
	}
	ipodmarks_status_t status;
	ipodmarks_read(&status);
	device_state_t state;
	device_state_get(&state);
	status.loaded = state.live || state.current_file[0] != '\0';
	status.playing = state.status == AUDIO_STATUS_PLAYING;
	ipodmarks_set(&marks, &status);
	lv_obj_update_layout(clock_label);
	int x = lv_obj_get_x(clock_label) + lv_obj_get_width(clock_label) + 7;
	lv_obj_set_pos(marks.wifi, x, 3);
	lv_obj_set_pos(marks.bt, status.wifi_on ? x + 17 : x, 3);
}

static void timer_cb(lv_timer_t *timer) {
	(void)timer;
	if (screenlock_is_up() && power_screen_is_on()) {
		bar_refresh();
	}
}

static void come_up(stage_t which) {
	ask(which);
	bar_refresh();
	lv_obj_set_hidden(veil, false);
	lv_obj_move_foreground(veil);
}

static void go_away(void) {
	lv_obj_set_hidden(veil, true);
	ipodmenu_refresh(menu);
	wheel_refresh();
	// The menu is about a code there is.
	if (!has_code() && lv_screen_active() == menu_screen) {
		switcher_navigate_back();
	}
}

static void forget(void) {
	config_set(SECTION, "code", "");
	config_save();
}

static void unlock(void) {
	locked = false;
	config_set_bool(SECTION, "locked", false);
	config_save();
	go_away();
}

static void ask_to(purpose_t what) {
	purpose = what;
	come_up(ASK);
}

static void lock_now(void) {
	locked = true;
	config_set_bool(SECTION, "locked", true);
	config_save();
	ask_to(TO_UNLOCK);
}

// A way back in for someone who can take the card out.
static bool card_opens(void) {
	char path[PATH_MAX];
	snprintf(path, sizeof(path), "%s/unlock.txt", root);
	if (access(path, F_OK) != 0) {
		return false;
	}
	forget();
	unlock();
	return true;
}

static void code_given(void) {
	switch (purpose) {
	case TO_UNLOCK:
		unlock();
		break;
	case TO_RESET:
		ask(CHOOSE);
		break;
	case TO_FORGET:
		forget();
		go_away();
		break;
	}
}

// On to the menu, where Lock is the row chosen.
static void code_set(void) {
	go_away();
	if (lv_screen_active() == menu_screen) {
		wheel_page_shown(menu_screen, true);
	} else {
		switch_screen(menu_screen);
	}
}

static void whole_code(void) {
	char code[DIGITS + 1];
	for (int i = 0; i < DIGITS; i++) {
		code[i] = (char)('0' + entered[i]);
	}
	code[DIGITS] = '\0';
	switch (stage) {
	case ASK:
		if (strcmp(code, config_get(SECTION, "code", "")) == 0) {
			code_given();
		} else if (!card_opens()) {
			ask(ASK);
			say("screenlock_wrong"); // until the next digit is turned
		}
		break;
	case CHOOSE:
		snprintf(first, sizeof(first), "%s", code);
		ask(AGAIN);
		break;
	case AGAIN:
		if (strcmp(code, first) != 0) {
			ask(CHOOSE);
			say("screenlock_differ");
			break;
		}
		config_set(SECTION, "code", code);
		config_save();
		code_set();
		break;
	}
}

static void digit_done(void) {
	if (at == 0) {
		prompt();
	}
	if (++at == DIGITS) {
		whole_code();
	} else {
		repaint();
	}
}

bool screenlock_is_up(void) { return veil && !lv_obj_is_hidden(veil); }

void screenlock_turn(bool down) {
	entered[at] = (entered[at] + (down ? 9 : 1)) % 10;
	prompt();
	repaint();
}

void screenlock_select(void) { digit_done(); }

void screenlock_back(void) {
	if (at > 0) {
		at--;
		repaint();
	} else if (!locked) {
		go_away();
	}
}

static void bar_cb(lv_event_t *e) {
	(void)e;
	screenlock_back();
}

// A finger turns the digit it slides over, and a tap does what Play does; on
// another digit it goes to that one.
static void cell_cb(lv_event_t *e) {
	static int from;
	static bool turned;
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	lv_event_code_t code = lv_event_get_code(e);
	if (code == LV_EVENT_CLICKED) {
		if (turned) {
			return;
		}
		if (i == at) {
			digit_done();
		} else {
			at = i;
			repaint();
		}
		return;
	}
	lv_point_t point;
	lv_indev_get_point(lv_indev_active(), &point);
	if (code == LV_EVENT_PRESSED) {
		from = point.y;
		turned = false;
	} else if (code == LV_EVENT_PRESSING) {
		while (LV_ABS(point.y - from) >= TURN_PX) {
			bool down = point.y > from;
			from += down ? TURN_PX : -TURN_PX;
			at = i;
			turned = true;
			screenlock_turn(down);
		}
	}
}

static uint32_t shade(const stop_t *stops, int count, int y) {
	int i = 0;
	while (i < count - 2 && y >= stops[i + 1].at) {
		i++;
	}
	const stop_t *a = &stops[i], *b = &stops[i + 1];
	int part = LV_CLAMP(0, y - a->at, b->at - a->at), whole = b->at - a->at;
	uint32_t out = 0;
	for (int shift = 16; shift >= 0; shift -= 8) {
		int p = (int)(a->rgb >> shift & 255), q = (int)(b->rgb >> shift & 255);
		out |= (uint32_t)(p + (q - p) * part / whole) << shift;
	}
	return out;
}

// A panel of `w` by `h` with its corners taken off by 3, 1 and 1 pixels.
static void panel(lv_event_t *e, int x, int y, int w, int h, const stop_t *stops, int count) {
	for (int row = 0; row < h; row++) {
		int near = LV_MIN(row, h - 1 - row), cut = near == 0 ? 3 : near < 3 ? 1 : 0;
		uint32_t rgb = shade(stops, count, row);
		ipodmarks_rect(e, x + cut, y + row, w - 2 * cut, 1, rgb, LV_OPA_COVER);
		if (cut) {
			ipodmarks_rect(e, x + cut - 1, y + row, 1, 1, rgb, LV_OPA_50);
			ipodmarks_rect(e, x + w - cut, y + row, 1, 1, rgb, LV_OPA_50);
		}
	}
}

static void veil_draw_cb(lv_event_t *e) {
	const lv_area_t *clip = &lv_event_get_layer(e)->_clip_area;
	for (int y = LV_MAX(0, clip->y1); y <= LV_MIN(screen_h - 1, clip->y2); y++) {
		ipodmarks_rect(e, 0, y, screen_w, 1, y < BAR_H ? shade(STOPS(BAR), y) : shade(STOPS(GROUND), y), LV_OPA_COVER);
	}
	for (int i = 0; i < (int)sizeof(UNDER); i++) {
		ipodmarks_rect(e, (screen_w - DIAL_W) / 2 + 2 + 2 * i, DIAL_Y + DIAL_H + i, DIAL_W - 4 - 4 * i, 1, 0x000000, UNDER[i]);
	}
}

static void dial_draw_cb(lv_event_t *e) {
	panel(e, 0, 0, DIAL_W, DIAL_H, STOPS(DIAL));
	int middle = DIAL_W / 2 + (2 * at - DIGITS + 1) * CELL_PITCH / 2;
	panel(e, middle - CELL_W / 2, CELL_Y, CELL_W, CELL_H, STOPS(CELL));
}

static lv_obj_t *plain(lv_obj_t *parent, int x, int y, int w, int h) {
	lv_obj_t *obj = lv_obj_create(parent);
	lv_obj_remove_style_all(obj);
	lv_obj_set_pos(obj, x, y);
	lv_obj_set_size(obj, w, h);
	lv_obj_set_scrollable(obj, false);
	return obj;
}

static lv_obj_t *words(lv_obj_t *parent, const lv_font_t *font, uint32_t rgb) {
	lv_obj_t *label = lv_label_create(parent);
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_style_text_color(label, lv_color_hex(rgb), 0);
	return label;
}

static void build_veil(void) {
	veil = plain(lv_layer_top(), 0, 0, screen_w, screen_h);
	// Said to cover everything, so that what is behind is not drawn.
	lv_obj_set_style_bg_color(veil, lv_color_hex(0x5f9aab), 0);
	lv_obj_set_style_bg_opa(veil, LV_OPA_COVER, 0);
	lv_obj_add_event_cb(veil, veil_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
	lv_obj_set_hidden(veil, true);
	wheel_exempt(veil); // the keys turn the digits: see screenlock_turn()

	lv_obj_t *bar = plain(veil, 0, 0, screen_w, BAR_H);
	lv_obj_add_event_cb(bar, bar_cb, LV_EVENT_CLICKED, NULL);
	clock_label = words(bar, &font_ipod_sub, 0xffffff);
	lv_label_set_text(clock_label, "");
	ipodbar_place(clock_label, &font_ipod_sub, 7, 15);
	ipodmarks_build(&marks, bar, lv_color_white(), false);
	lv_obj_set_pos(marks.battery, screen_w - 7 - IPODMARKS_BATTERY_W, 4);
	lv_obj_set_pos(marks.play, screen_w - 7 - IPODMARKS_BATTERY_W - 6 - IPODMARKS_PLAY_W, 4);

	lv_obj_t *lock = lv_image_create(veil);
	lv_image_set_src(lock, &lockpicture);
	lv_obj_set_pos(lock, (screen_w - lockpicture.header.w) / 2, LOCK_Y);

	dial = plain(veil, (screen_w - DIAL_W) / 2, DIAL_Y, DIAL_W, DIAL_H);
	lv_obj_add_event_cb(dial, dial_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
	for (int i = 0; i < DIGITS; i++) {
		cells[i] = plain(dial, DIAL_W / 2 + (2 * i - DIGITS) * CELL_PITCH / 2, 0, CELL_PITCH, DIAL_H);
		lv_obj_set_ext_click_area(cells[i], 14);
		lv_obj_add_event_cb(cells[i], cell_cb, LV_EVENT_PRESSED, (void *)(intptr_t)i);
		lv_obj_add_event_cb(cells[i], cell_cb, LV_EVENT_PRESSING, (void *)(intptr_t)i);
		lv_obj_add_event_cb(cells[i], cell_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
		numbers[i] = words(cells[i], &font_ipod_dial, 0xffffff);
		lv_obj_set_width(numbers[i], CELL_PITCH);
		lv_obj_set_style_text_align(numbers[i], LV_TEXT_ALIGN_CENTER, 0);
		ipodbar_place(numbers[i], &font_ipod_dial, 0, DIGIT_BASE);
	}

	title = words(veil, &font_ipod_ask, 0xffffff);
	lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
	lv_obj_set_size(title, screen_w - 8, lv_font_get_line_height(&font_ipod_ask));
	lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
	ipodbar_place(title, &font_ipod_ask, 4, ASK_BASE);
	power_pause_in_standby(lv_timer_create(timer_cb, 1000, NULL));
}

static void reset_code(void) { ask_to(TO_RESET); }

static void forget_code(void) { ask_to(TO_FORGET); }

static const ipodmenu_item_t ITEMS[] = {
	{.label = "screenlock_lock", .action = lock_now, .at_once = true},
	{.label = "screenlock_change", .action = reset_code, .at_once = true},
	{.label = "screenlock_forget", .action = forget_code, .at_once = true},
};

void screenlock_open(void) {
	if (has_code()) {
		switch_screen(menu_screen);
	} else {
		come_up(CHOOSE);
	}
}

void screenlock_init(gui_config_t *cfg) {
	root = cfg->sd_root_path ? cfg->sd_root_path : "";
	screen_w = (int)cfg->screen_width;
	screen_h = (int)cfg->screen_height;
	menu_screen = lv_obj_create(NULL);
	menu = ipodmenu_build(menu_screen, "screen_lock");
	ipodmenu_add_items(menu, ITEMS, (int)(sizeof(ITEMS) / sizeof(ITEMS[0])));
	build_veil();
	locked = has_code() && config_get_bool(SECTION, "locked", false);
	if (locked) {
		ask_to(TO_UNLOCK);
	}
}
