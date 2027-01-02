#include "cardmedia.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "src/gui/library/pictureview.h"
#include "src/gui/shell/ipodmenu.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/video/videoplayer_ui.h"
#include "src/system/core/lang.h"

#define ENTRIES_MAX 500
#define DEPTH_MAX 4

// What the two players behind this page can open: see filespage.c.
static const char *const VIDEO_TYPES[] = {"mpg", "mpeg", "mpe", "mpv", "m1v", NULL};
static const char *const PHOTO_TYPES[] = {"png", "jpg", "jpeg", NULL};
static const char *const LIST_TYPES[] = {"m3u", "m3u8", NULL};

// The folders of each kind, in the card's root and in its Videos folder.
static const struct {
	const char *title;
	const char *const *types;
	const char *folders[4];
} KINDS[] = {
	[CARDMEDIA_MOVIES] = {"movies", VIDEO_TYPES, {"Movies"}},
	[CARDMEDIA_RENTALS] = {"rentals", VIDEO_TYPES, {"Rentals"}},
	[CARDMEDIA_TV_SHOWS] = {"tv_shows", VIDEO_TYPES, {"TV Shows", "TV"}},
	[CARDMEDIA_MUSIC_VIDEOS] = {"music_videos", VIDEO_TYPES, {"Music Videos"}},
	[CARDMEDIA_VIDEO_PLAYLISTS] = {"video_playlists", LIST_TYPES, {"Video Playlists"}},
	[CARDMEDIA_PHOTOS] = {"photos", PHOTO_TYPES, {"Photos", "Pictures", "DCIM"}},
};
#define KIND_COUNT ((int)(sizeof(KINDS) / sizeof(KINDS[0])))

// The page itself, and the one a playlist on it opens.
typedef struct {
	lv_obj_t *screen;
	ipodmenu_t *menu;
	char *files[ENTRIES_MAX];
	int count;
} shelf_t;

static shelf_t shelf, inside;
static const char *root;
static cardmedia_kind_t shown;

static const char *name_of(const char *path) {
	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

static bool is_type(const char *name, const char *const *types) {
	const char *dot = strrchr(name, '.');
	for (int i = 0; dot && types[i]; i++) {
		if (strcasecmp(dot + 1, types[i]) == 0) {
			return true;
		}
	}
	return false;
}

static void keep(shelf_t *s, const char *path) {
	char *copy = s->count < ENTRIES_MAX ? strdup(path) : NULL;
	if (copy) {
		s->files[s->count++] = copy;
	}
}

// A folder that has a row of its own in the menu.
static bool is_other_kind(const char *name) {
	for (int k = 0; k < KIND_COUNT; k++) {
		for (int i = 0; k != CARDMEDIA_MOVIES && i < 4 && KINDS[k].folders[i]; i++) {
			if (strcasecmp(name, KINDS[k].folders[i]) == 0) {
				return true;
			}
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
	while (shelf.count < ENTRIES_MAX && (entry = readdir(dir))) {
		char path[PATH_MAX];
		if (entry->d_name[0] == '.' ||
			snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name) >= (int)sizeof(path)) {
			continue;
		}
		// A name with a type is a file, and only the others are asked about.
		if (is_type(entry->d_name, KINDS[shown].types)) {
			keep(&shelf, path);
			continue;
		}
		struct stat st;
		if (depth < DEPTH_MAX && stat(path, &st) == 0 && S_ISDIR(st.st_mode) &&
			!(shown == CARDMEDIA_MOVIES && is_other_kind(entry->d_name))) {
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

static void play(const char *path) {
	bool opened = shown == CARDMEDIA_PHOTOS ? pictureview_open(path) : videoplayer_ui_open(path);
	if (!opened) {
		gui_notify_popup("files_text_unreadable");
	}
}

static void empty(shelf_t *s) {
	while (s->count > 0) {
		free(s->files[--s->count]);
	}
	ipodmenu_clear(s->menu);
}

static void name_shown(const char *path, char *out, size_t size) {
	snprintf(out, size, "%s", name_of(path));
	char *dot = strrchr(out, '.');
	if (dot && dot != out) {
		*dot = '\0';
	}
}

static void fill(shelf_t *s, void (*pick)(int id)) {
	for (int i = 0; i < s->count; i++) {
		char text[NAME_MAX + 1];
		name_shown(s->files[i], text, sizeof(text));
		ipodmenu_add_text(s->menu, text, NULL, pick, i);
	}
}

static void inside_picked(int id) { play(inside.files[id]); }

// A playlist's own lines: paths, from its folder or from the card's root.
static void open_playlist(const char *path) {
	empty(&inside);
	FILE *f = fopen(path, "r");
	char line[PATH_MAX];
	while (f && fgets(line, sizeof(line), f)) {
		char *text = strncmp(line, "\xEF\xBB\xBF", 3) == 0 ? line + 3 : line;
		text[strcspn(text, "\r\n")] = '\0';
		for (char *p = text; *p; p++) {
			*p = *p == '\\' ? '/' : *p;
		}
		if (text[0] == '#' || !is_type(text, VIDEO_TYPES)) {
			continue;
		}
		char full[PATH_MAX];
		int wrote = text[0] == '/' ? snprintf(full, sizeof(full), "%s%s", root, text)
								   : snprintf(full, sizeof(full), "%.*s%s", (int)(name_of(path) - path), path, text);
		if (wrote < (int)sizeof(full)) {
			keep(&inside, full);
		}
	}
	if (f) {
		fclose(f);
	}
	char title[NAME_MAX + 1];
	name_shown(path, title, sizeof(title));
	ipodmenu_set_title(inside.menu, title);
	fill(&inside, inside_picked);
	ipodmenu_set_note(inside.menu, inside.count ? NULL : tr("video_playlist_empty"));
	switch_screen(inside.screen);
}

static void picked(int id) {
	if (shown == CARDMEDIA_VIDEO_PLAYLISTS) {
		open_playlist(shelf.files[id]);
	} else {
		play(shelf.files[id]);
	}
}

static void read_named(const char *folder) {
	char path[PATH_MAX];
	if (snprintf(path, sizeof(path), "%s/%s", root, folder) < (int)sizeof(path)) {
		read_folder(path, 0);
	}
}

static void read_kind(void) {
	if (shown == CARDMEDIA_MOVIES) {
		read_named("Videos"); // loose ones, and every folder that is not another kind's
		read_named("Video");
	}
	for (int i = 0; i < 4 && KINDS[shown].folders[i]; i++) {
		const char *name = KINDS[shown].folders[i];
		read_named(name);
		if (shown != CARDMEDIA_MOVIES && shown != CARDMEDIA_PHOTOS) {
			char within[64];
			snprintf(within, sizeof(within), "Videos/%s", name);
			read_named(within);
		}
	}
}

void cardmedia_open(cardmedia_kind_t kind) {
	if (!gui_card_available()) {
		gui_notify_no_card();
		return;
	}
	empty(&shelf);
	shown = kind;
	read_kind();
	qsort(shelf.files, (size_t)shelf.count, sizeof(shelf.files[0]), by_name);
	ipodmenu_set_title(shelf.menu, tr(KINDS[kind].title));
	fill(&shelf, picked);

	// The first folder is the name an empty page tells.
	char note[400], folder[64];
	snprintf(folder, sizeof(folder), "Videos/%s", KINDS[kind].folders[0]);
	snprintf(note, sizeof(note), tr(kind == CARDMEDIA_PHOTOS			? "photos_empty"
									: kind == CARDMEDIA_VIDEO_PLAYLISTS ? "video_playlists_empty"
																		: "videos_empty"),
			 folder);
	ipodmenu_set_note(shelf.menu, shelf.count ? NULL : note);
	switch_screen(shelf.screen);
}

static void shelf_build(shelf_t *s) {
	s->screen = lv_obj_create(NULL);
	s->menu = ipodmenu_build(s->screen, "videos");
}

void cardmedia_init(gui_config_t *cfg) {
	root = cfg->sd_root_path ? cfg->sd_root_path : "";
	shelf_build(&shelf);
	shelf_build(&inside);
}
