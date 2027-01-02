#include "cardmedia.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/pictureview.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/video/videoplayer_ui.h"
#include "src/system/core/lang.h"

#define ENTRIES_MAX 500
#define DEPTH_MAX 4
#define ROW_H 44

lv_obj_t *cardmedia_screen;

static const char *const VIDEO_FOLDERS[] = {"Videos", "Video", "Movies", NULL};
static const char *const PHOTO_FOLDERS[] = {"Photos", "Pictures", "DCIM", NULL};
// What the two players behind this page can open: see filespage.c.
static const char *const VIDEO_TYPES[] = {"mpg", "mpeg", "mpe", "mpv", "m1v", NULL};
static const char *const PHOTO_TYPES[] = {"png", "jpg", "jpeg", NULL};

static gui_config_t *page_cfg;
static lv_obj_t *page_title;
static lv_obj_t *list;
static cardmedia_kind_t shown;
static char *files[ENTRIES_MAX];
static int file_count;

static const char *name_of(const char *path) {
	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

static bool is_wanted(const char *name) {
	const char *const *types = shown == CARDMEDIA_VIDEOS ? VIDEO_TYPES : PHOTO_TYPES;
	const char *dot = strrchr(name, '.');
	for (int i = 0; dot && types[i]; i++) {
		if (strcasecmp(dot + 1, types[i]) == 0) {
			return true;
		}
	}
	return false;
}

static void read_folder(const char *folder, int depth) {
	DIR *dir = opendir(folder);
	if (!dir) {
		return;
	}
	struct dirent *entry;
	while (file_count < ENTRIES_MAX && (entry = readdir(dir))) {
		char path[PATH_MAX];
		if (entry->d_name[0] == '.' ||
			snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name) >= (int)sizeof(path)) {
			continue;
		}
		// A name with a type is a file, and only the others are asked about.
		if (is_wanted(entry->d_name)) {
			char *copy = strdup(path);
			if (copy) {
				files[file_count++] = copy;
			}
			continue;
		}
		struct stat st;
		if (depth < DEPTH_MAX && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
			read_folder(path, depth + 1);
		}
	}
	closedir(dir);
}

static int by_name(const void *a, const void *b) {
	const char *x = *(char *const *)a, *y = *(char *const *)b;
	int order = strcasecmp(name_of(x), name_of(y));
	return order ? order : strcmp(x, y);
}

static void row_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return; // a swipe across the row, not a tap on it
	}
	int index = (int)(intptr_t)lv_event_get_user_data(e);
	if (index >= file_count) {
		return;
	}
	bool opened = shown == CARDMEDIA_VIDEOS ? videoplayer_ui_open(files[index]) : pictureview_open(files[index]);
	if (!opened) {
		gui_notify_popup("files_text_unreadable");
	}
}

static void row_build(int index) {
	lv_obj_t *row = lv_btn_create(list);
	lv_obj_set_size(row, lv_pct(100), ROW_H);
	lv_obj_add_style(row, &theme_style_card, 0);
	lv_obj_add_style(row, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_radius(row, 8, 0);
	lv_obj_set_style_border_width(row, 0, 0);
	lv_obj_set_style_shadow_width(row, 0, 0);
	lv_obj_set_style_pad_hor(row, 8, 0);
	lv_obj_set_style_pad_ver(row, 2, 0);
	lv_obj_set_event_bubble(row, true);
	lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)index);

	char text[NAME_MAX + 1];
	snprintf(text, sizeof(text), "%s", name_of(files[index]));
	char *dot = strrchr(text, '.');
	if (dot && dot != text) {
		*dot = '\0';
	}
	lv_obj_t *label = lv_label_create(row);
	lv_label_set_text(label, text);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	lv_obj_set_size(label, lv_pct(100), lv_font_get_line_height(&font_ui_22));
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, &font_ui_22, 0);
	lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
}

static void rebuild(void) {
	while (file_count > 0) {
		free(files[--file_count]);
	}
	lv_obj_clean(list);

	const char *const *folders = shown == CARDMEDIA_VIDEOS ? VIDEO_FOLDERS : PHOTO_FOLDERS;
	const char *root = page_cfg->sd_root_path ? page_cfg->sd_root_path : "";
	for (int i = 0; folders[i]; i++) {
		char folder[PATH_MAX];
		if (snprintf(folder, sizeof(folder), "%s/%s", root, folders[i]) < (int)sizeof(folder)) {
			read_folder(folder, 0);
		}
	}
	qsort(files, (size_t)file_count, sizeof(files[0]), by_name);
	for (int i = 0; i < file_count; i++) {
		row_build(i);
	}
	if (file_count == 0) {
		lv_obj_t *note = lv_label_create(list);
		lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
		lv_obj_set_width(note, lv_pct(100));
		lv_label_set_text(note, tr(shown == CARDMEDIA_VIDEOS ? "videos_empty" : "photos_empty"));
		lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, 0);
		lv_obj_set_style_pad_top(note, 50, 0);
		lv_obj_add_style(note, &theme_style_text_dim, 0);
		lv_obj_set_style_text_font(note, &font_ui_22, 0);
	}
}

void cardmedia_open(cardmedia_kind_t kind) {
	if (!gui_card_available()) {
		gui_notify_no_card();
		return;
	}
	shown = kind;
	lv_label_set_text(page_title, tr(kind == CARDMEDIA_VIDEOS ? "videos" : "photos"));
	settingsrow_title_realign(page_title);
	rebuild();
	switch_screen(cardmedia_screen);
}

void cardmedia_init(gui_config_t *cfg) {
	page_cfg = cfg;
	list = settingsrow_page(cardmedia_screen, cfg, "photos");
	page_title = settingsrow_page_title(cardmedia_screen);
	lv_obj_set_style_pad_row(list, 6, 0);
	player_sheet_attach_drag(list, true);
}
