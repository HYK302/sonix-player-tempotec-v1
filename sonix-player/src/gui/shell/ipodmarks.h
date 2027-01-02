#ifndef IPODMARKS_H
#define IPODMARKS_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// The marks in an iPod title bar -- play or pause, the battery -- and, beside
// them, the two radios the original had neither of. Square to the pixel, as the
// original's were: measured off it and drawn a pixel row at a time.

typedef struct {
	bool wifi_on;
	int wifi_bars; // 0..3, or -1 while it is on and attached to nothing
	bool bt_on;
	bool bt_connected;
	bool loaded; // there is something to play or pause
	bool playing;
	int battery; // per cent, or -1 when it is not known
	bool charging;
} ipodmarks_status_t;

// What the device says now. `loaded` and `playing` are left to the caller.
void ipodmarks_read(ipodmarks_status_t *out);

#define IPODMARKS_PLAY_W 10
#define IPODMARKS_PLAY_H 11
#define IPODMARKS_BATTERY_W 24
#define IPODMARKS_BATTERY_H 11
#define IPODMARKS_RADIO 14

typedef struct {
	lv_obj_t *wifi;
	lv_obj_t *bt;
	lv_obj_t *play;
	lv_obj_t *battery;
	ipodmarks_status_t shown;
	lv_color_t ink;
	bool green; // the menus' battery: green glass rather than ink
} ipodmarks_t;

// Creates the four as children of `bar`; where they stand is the caller's.
void ipodmarks_build(ipodmarks_t *m, lv_obj_t *bar, lv_color_t ink, bool green);

// Repaints what has changed since the last call and nothing else.
void ipodmarks_set(ipodmarks_t *m, const ipodmarks_status_t *status);

// One solid rectangle from inside a draw event, at `x`, `y` of the object.
void ipodmarks_rect(lv_event_t *e, int x, int y, int w, int h, uint32_t rgb, lv_opa_t opa);

#endif // IPODMARKS_H
