#include "listmarks.h"

#include "src/gui/shell/ipodmarks.h"

static void sheet(lv_event_t *e, int x, int y, int w, int h, int radius, uint32_t top, uint32_t foot) {
	lv_area_t at;
	lv_obj_get_coords(lv_event_get_target_obj(e), &at);
	lv_draw_rect_dsc_t dsc;
	lv_draw_rect_dsc_init(&dsc);
	dsc.radius = radius;
	dsc.bg_opa = LV_OPA_COVER;
	dsc.bg_color = lv_color_hex(top);
	dsc.bg_grad.dir = LV_GRAD_DIR_VER;
	dsc.bg_grad.stops_count = 2;
	dsc.bg_grad.stops[0] = (lv_grad_stop_t){.color = lv_color_hex(top), .opa = LV_OPA_COVER, .frac = 0};
	dsc.bg_grad.stops[1] = (lv_grad_stop_t){.color = lv_color_hex(foot), .opa = LV_OPA_COVER, .frac = 255};
	lv_area_t area = {at.x1 + x, at.y1 + y, at.x1 + x + w - 1, at.y1 + y + h - 1};
	lv_draw_rect(lv_event_get_layer(e), &dsc, &area);
}

#define NOTE_RGB 0x0a1626

void listmarks_all_songs(lv_event_t *e) {
	sheet(e, 0, 0, LISTMARKS_ALL_SIDE, LISTMARKS_ALL_SIDE, 0, 0x475259, 0x030710);
	// The sheet behind shows two of its edges.
	sheet(e, 8, 7, 30, 30, 2, 0xd4dce0, 0xa9b4bd);
	sheet(e, 11, 10, 28, 28, 1, 0x39454d, 0x1a2227);
	sheet(e, 13, 13, 30, 29, 3, 0xccd5dd, 0x93a2b2);
	sheet(e, 14, 14, 28, 27, 2, 0xb0bfcd, 0x7a8a9d);
	// The note: its stem, the flag going down to the right, the head.
	ipodmarks_rect(e, 26, 17, 2, 18, NOTE_RGB, LV_OPA_COVER);
	for (int i = 0; i < 6; i++) {
		ipodmarks_rect(e, 27 + i, 18 + i, 1, i < 4 ? 5 - i / 2 : 3, NOTE_RGB, LV_OPA_COVER);
	}
	sheet(e, 21, 32, 7, 6, 3, NOTE_RGB, NOTE_RGB);
}

void listmarks_speaker(lv_event_t *e, int x, int y, uint32_t rgb) {
	// Its upper half; the lower is the same upside down.
	static const char *const ROWS[LISTMARKS_SPEAKER_H / 2] = {
		".....#+.....-+...", "....##+......-+..", "...###+..-+...+-.",
		"..####-...+-..-+.", ".####+....-+...+.", "#####-.....+...+-",
	};
	for (int row = 0; row < LISTMARKS_SPEAKER_H; row++) {
		const char *line = ROWS[LV_MIN(row, LISTMARKS_SPEAKER_H - 1 - row)];
		for (int i = 0; line[i]; i++) {
			if (line[i] != '.') {
				ipodmarks_rect(e, x + i, y + row, 1, 1, rgb, line[i] == '#' ? 255 : line[i] == '+' ? 150 : 70);
			}
		}
	}
}
