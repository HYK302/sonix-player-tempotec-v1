#include "ipodmarks.h"

#include <stdlib.h>
#include <string.h>

#include "src/gui/shell/icons.h"
#include "src/gui/shell/theme.h"
#include "src/system/bluetooth/bluetooth.h"
#include "src/system/net/wifi.h"
#include "src/system/playback/device_state.h"

#define IDLE_OPA LV_OPA_40 // a radio that is on and has nobody at the other end
#define BATTERY_LOW 15
#define LOW_RGB 0xe0392f

// The battery, from its left edge: a one pixel box, one pixel of air, the
// charge, and the terminal.
#define BOX_W 22
#define CHARGE_X 2
#define CHARGE_W 18
#define CHARGE_Y 2
#define CHARGE_H 7
#define NUB_Y 3
#define NUB_H 5

// The menus' green battery, top to bottom: its glass, its edge, and the glass
// with no charge behind it.
static const uint32_t GREEN[IPODMARKS_BATTERY_H] = {0xa3a995, 0xd9e6bd, 0xecfacf, 0xe2f4bf, 0xcde8a6, 0xaed07c,
													0x90b856, 0x88ab4f, 0x82a34c, 0x86a05c, 0x8b9480};
static const uint32_t GREEN_EDGE[IPODMARKS_BATTERY_H] = {0xa3a995, 0xb0b5a0, 0xb9bda9, 0xb0b69d, 0xa3ad8c, 0x90a070,
														 0x84965f, 0x7e9060, 0x7f9064, 0x868f74, 0x8b9480};
static const uint32_t EMPTY[IPODMARKS_BATTERY_H] = {0xa3a995, 0xf0f0f0, 0xfafafa, 0xf4f4f4, 0xeaeaea, 0xdedede,
													0xd2d2d2, 0xcbcbcb, 0xc6c6c6, 0xc2c2c2, 0x8b9480};
#define GREEN_NUB 0xa5a99d

static const char *const BOLT[CHARGE_H] = {"...#.", "..##.", ".##..", "#####", "..##.", ".##..", ".#..."};

void ipodmarks_read(ipodmarks_status_t *out) {
	memset(out, 0, sizeof(*out));
	out->battery = -1;
	out->wifi_bars = -1;
	out->wifi_on = wifi_get_enabled();
	if (out->wifi_on) {
		wifi_status_t wifi;
		wifi_get_status(&wifi);
		if (wifi.state == WIFI_STATE_CONNECTED) {
			out->wifi_bars = wifi.bars;
		}
	}
	out->bt_on = bluetooth_get_enabled();
	out->bt_connected = out->bt_on && bluetooth_get_state() == BT_STATE_CONNECTED;
	device_state_t state;
	device_state_get(&state);
	if (state.battery_percent[0] >= '0' && state.battery_percent[0] <= '9') {
		out->battery = LV_MIN(atoi(state.battery_percent), 100);
	}
	out->charging = state.battery_charging;
}

void ipodmarks_rect(lv_event_t *e, int x, int y, int w, int h, uint32_t rgb, lv_opa_t opa) {
	if (w <= 0 || h <= 0) {
		return;
	}
	lv_area_t at;
	lv_obj_get_coords(lv_event_get_target_obj(e), &at);
	lv_draw_fill_dsc_t dsc;
	lv_draw_fill_dsc_init(&dsc);
	dsc.color = lv_color_hex(rgb);
	dsc.opa = opa;
	lv_area_t area = {at.x1 + x, at.y1 + y, at.x1 + x + w - 1, at.y1 + y + h - 1};
	lv_draw_fill(lv_event_get_layer(e), &dsc, &area);
}

static uint32_t rgb_of(lv_color_t c) { return (uint32_t)c.red << 16 | (uint32_t)c.green << 8 | c.blue; }

static void play_draw_cb(lv_event_t *e) {
	const ipodmarks_t *m = lv_event_get_user_data(e);
	uint32_t ink = rgb_of(m->ink);
	if (!m->shown.playing) {
		ipodmarks_rect(e, 0, 0, 3, IPODMARKS_PLAY_H, ink, LV_OPA_COVER);
		ipodmarks_rect(e, 6, 0, 3, IPODMARKS_PLAY_H, ink, LV_OPA_COVER);
		return;
	}
	// A triangle with its point at the right: each row is as long as the two
	// slanted sides leave it, its last pixel as strong as the part covered.
	for (int y = 0; y < IPODMARKS_PLAY_H; y++) {
		int off = LV_ABS(2 * y + 1 - IPODMARKS_PLAY_H);
		int length = IPODMARKS_PLAY_W * 256 * (IPODMARKS_PLAY_H - off) / IPODMARKS_PLAY_H;
		ipodmarks_rect(e, 0, y, length / 256, 1, ink, LV_OPA_COVER);
		ipodmarks_rect(e, length / 256, y, length % 256 ? 1 : 0, 1, ink, (lv_opa_t)(length % 256));
	}
}

static void bolt_draw(lv_event_t *e, uint32_t rgb) {
	for (int y = 0; y < CHARGE_H; y++) {
		for (int x = 0; BOLT[y][x]; x++) {
			if (BOLT[y][x] == '#') {
				ipodmarks_rect(e, BOX_W / 2 - 3 + x, CHARGE_Y + y, 1, 1, rgb, LV_OPA_COVER);
			}
		}
	}
}

static void battery_draw_cb(lv_event_t *e) {
	const ipodmarks_t *m = lv_event_get_user_data(e);
	int percent = LV_MAX(m->shown.battery, 0);
	bool low = percent <= BATTERY_LOW && !m->shown.charging;
	if (m->green) {
		int room = BOX_W - 2;
		int charge = m->shown.battery < 0 ? 0 : LV_MAX(1, (percent * room + 50) / 100);
		for (int y = 0; y < IPODMARKS_BATTERY_H; y++) {
			bool edge = y == 0 || y == IPODMARKS_BATTERY_H - 1;
			ipodmarks_rect(e, 0, y, BOX_W, 1, GREEN_EDGE[y], LV_OPA_COVER);
			if (!edge) {
				ipodmarks_rect(e, 1, y, room, 1, EMPTY[y], LV_OPA_COVER);
				ipodmarks_rect(e, 1, y, charge, 1, low ? LOW_RGB : GREEN[y], LV_OPA_COVER);
			}
		}
		ipodmarks_rect(e, BOX_W, NUB_Y, 2, NUB_H, GREEN_NUB, LV_OPA_COVER);
		if (m->shown.charging) {
			bolt_draw(e, 0x2f3f1c);
		}
		return;
	}
	uint32_t ink = rgb_of(m->ink);
	ipodmarks_rect(e, 0, 0, BOX_W, 1, ink, LV_OPA_COVER);
	ipodmarks_rect(e, 0, IPODMARKS_BATTERY_H - 1, BOX_W, 1, ink, LV_OPA_COVER);
	ipodmarks_rect(e, 0, 1, 1, IPODMARKS_BATTERY_H - 2, ink, LV_OPA_COVER);
	ipodmarks_rect(e, BOX_W - 1, 1, 1, IPODMARKS_BATTERY_H - 2, ink, LV_OPA_COVER);
	ipodmarks_rect(e, BOX_W, NUB_Y, 1, 1, ink, LV_OPA_COVER);
	ipodmarks_rect(e, BOX_W, NUB_Y + NUB_H - 1, 1, 1, ink, LV_OPA_COVER);
	ipodmarks_rect(e, BOX_W + 1, NUB_Y, 1, NUB_H, ink, LV_OPA_COVER);
	if (m->shown.battery >= 0) {
		ipodmarks_rect(e, CHARGE_X, CHARGE_Y, LV_MAX(1, (percent * CHARGE_W + 50) / 100), CHARGE_H, low ? LOW_RGB : ink,
					   LV_OPA_COVER);
	}
	if (m->shown.charging) {
		// Dark over the charge and ink past it, so it reads at any level.
		bolt_draw(e, percent >= 50 ? 0x3c3f44 : ink);
	}
}

static lv_obj_t *mark(lv_obj_t *bar, int w, int h, lv_event_cb_t draw, ipodmarks_t *m) {
	lv_obj_t *obj = lv_obj_create(bar);
	lv_obj_remove_style_all(obj);
	lv_obj_set_size(obj, w, h);
	lv_obj_set_clickable(obj, false);
	lv_obj_set_scrollable(obj, false);
	lv_obj_add_event_cb(obj, draw, LV_EVENT_DRAW_MAIN, m);
	return obj;
}

static lv_obj_t *radio(lv_obj_t *bar, const lv_image_dsc_t *src, lv_color_t ink) {
	lv_obj_t *icon = lv_image_create(bar);
	lv_obj_set_size(icon, IPODMARKS_RADIO, IPODMARKS_RADIO);
	lv_image_set_src(icon, src);
	theme_icon_fit_scale(icon, src, IPODMARKS_RADIO);
	lv_obj_set_style_image_recolor(icon, ink, 0);
	lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
	lv_obj_set_hidden(icon, true);
	return icon;
}

void ipodmarks_build(ipodmarks_t *m, lv_obj_t *bar, lv_color_t ink, bool green) {
	memset(m, 0, sizeof(*m));
	m->ink = ink;
	m->green = green;
	m->shown.battery = -1;
	m->wifi = radio(bar, &icon_wifi_max, ink);
	m->bt = radio(bar, &icon_bluetooth_status, ink);
	m->play = mark(bar, IPODMARKS_PLAY_W, IPODMARKS_PLAY_H, play_draw_cb, m);
	m->battery = mark(bar, IPODMARKS_BATTERY_W, IPODMARKS_BATTERY_H, battery_draw_cb, m);
	lv_obj_set_hidden(m->play, true);
}

static void opa_set(lv_obj_t *icon, lv_opa_t opa) {
	if (lv_obj_get_style_image_opa(icon, 0) != opa) {
		lv_obj_set_style_image_opa(icon, opa, 0);
	}
}

void ipodmarks_set(ipodmarks_t *m, const ipodmarks_status_t *s) {
	ipodmarks_status_t was = m->shown;
	m->shown = *s;

	lv_obj_set_hidden(m->wifi, !s->wifi_on);
	if (s->wifi_on) {
		// Told as the status bar tells it: at least one arc when connected,
		// and the whole fan, faded, when not.
		const lv_image_dsc_t *src = s->wifi_bars == 0 || s->wifi_bars == 1 ? &icon_wifi_low
									: s->wifi_bars == 2					   ? &icon_wifi_high
																		   : &icon_wifi_max;
		if (lv_image_get_src(m->wifi) != src) {
			lv_image_set_src(m->wifi, src);
			theme_icon_fit_scale(m->wifi, src, IPODMARKS_RADIO);
		}
		opa_set(m->wifi, s->wifi_bars < 0 ? IDLE_OPA : LV_OPA_COVER);
	}
	lv_obj_set_hidden(m->bt, !s->bt_on);
	opa_set(m->bt, s->bt_connected ? LV_OPA_COVER : IDLE_OPA);

	lv_obj_set_hidden(m->play, !s->loaded);
	if (was.playing != s->playing) {
		lv_obj_invalidate(m->play);
	}
	if (was.battery != s->battery || was.charging != s->charging) {
		lv_obj_invalidate(m->battery);
	}
}
